/** @file cad-tests.cc
 * @brief Exercise actual exchange formats, exact edits and mixed project round trips.
 */
#include "app/sr3d/model/surface/exact.h"
#include "app/sr3d/model/surface/primitive-grip.h"
#include "app/sr3d/model/surface/blend-grip.h"
#include "solid-audit.h"
#include "app/sr3d/model/surface/circular.h"
#include <numbers>
#include "app/sr3d/model/surface/boundary-snap.h"
#include "app/sr3d/model/surface/bridge-handles.h"
#include "app/sr3d/model/project-part.h"
#include "solid/io/geometry.h"
#include "solid/topo/axial-separation.h"
#include "solid/nurbs/interpolate.h"
#include "components/nerion/asset/model/loader.h"
#include "components/nerion/scene/mesh.h"
#include "app/sr3d/components/module/surface/extrusion-handles.h"
#include "app/sr3d/components/module/surface/extrude-input.h"
#include "app/sr3d/components/module/surface/gesture.h"
#include "components/nerion/scene/camera/perspective.h"
#include "components/nerion/scene/scene.h"
#include "app/sr3d/components/module/surface/circular-input.h"
#include "components/nerion/asset/surface/surface-loader.h"
#include "app/sr3d/components/act/aio/m.h"
#include "app/sr3d/components/module/surface/palette.h"
#include "app/sr3d/components/module/surface/shortcuts.h"
#include "app/sr3d/components/module/surface/sketch-input.h"
#include "app/sr3d/components/module/surface/knife-input.h"
#include "app/sr3d/components/module/surface/profile-pick.h"
#include "app/sr3d/components/module/surface/line-dimensions.h"
#include "app/sr3d/components/module/surface/boolean-frame.h"
#include "app/sr3d/model/surface/to-mesh.h"
#include <fstream>
#include <iostream>
#include <chrono>
using namespace XOS::Sr3d::Detail;
namespace CAD = XOS::TS::Solid;
using Tool    = SurfaceTool;
using Domain  = SurfaceDomain;

void Check(bool ok, const char* name) {
    if (!ok) {
        throw std::runtime_error(name);
    }
}

void CheckPrimitiveGrips(const SurfaceModel& source) {
    for (auto tool : {Tool::BOX, Tool::CYLINDER, Tool::BALL, Tool::PATCH, Tool::TUBE, Tool::DISK}) {
        Check(SurfaceDrag::Supports(tool) && SurfaceDrag::Constrain(tool, false, -5000) == 1,
              "primitive pointer floor");
        for (int axis = 0; axis < 3; ++axis) {
            SurfaceOperation op{tool, Domain::BODY, 0, {0}, axis, 20.};
            auto initial = EditSurface(source, op);
            Check(bool(initial), "initial primitive grip");
            auto start = PrimitiveGrip::For(source, op, initial->surface_.get());
            const int rim = tool == Tool::PATCH || tool == Tool::DISK ? (axis + 1) % 3 : axis;
            auto expected = initial->surface_->pieces_.back().center_;
            expected[rim] += 10.;
            Check(glm::distance(start.point_, expected) < 1.e-6, "handle on new geometry");
            const glm::dvec2 extent(1260., 740.);
            auto clip = [](glm::dvec3 p, double w) {
                return glm::dvec4(p.x + .3 * p.z, p.y - .6 * p.z, 0., 120. * w + .4 * p.z + .2 * p.x);
            };
            auto pixel = [&](glm::dvec4 p) {
                return glm::dvec2(p) / p.w * extent * glm::dvec2(.5, -.5);
            };
            auto travel = AxisTravel::Project(clip(start.point_, 1.), clip(start.velocity_, 0.), extent);
            Check(bool(travel), "primitive perspective projection");
            auto last = start;
            for (double size : {32., .001, 1.001}) {
                op.amount_ = size;
                auto pending = PrimitiveGrip::For(source, op, initial->surface_.get());
                auto next = EditSurface(source, op);
                if (!next) std::cerr << "primitive " << int(tool) << " axis " << axis << " size " << size << '\n';
                Check(bool(next), "valid primitive at drag boundary");
                auto grip = PrimitiveGrip::For(source, op, next->surface_.get());
                Check(glm::distance(grip.point_, pending.point_) < 1.e-5, "no grip jump on evaluation");
                auto delta = pixel(clip(grip.point_, 1.)) - pixel(clip(last.point_, 1.));
                const double change = size == 1.001 ? 1. : size - 20.;
                Check(std::abs(travel->Distance(delta) - change) < 1.e-5, "full size from rim travel");
                if (size == .001) {
                    travel->Rebase(change);
                    last = grip;
                }
            }
        }
    }
}

void CheckSurfaceHandles() {
    using namespace XOS::Nerion;
    Scene               scene;
    PerspectiveCamera   camera{90, .01f, 200};
    constexpr PixelSize size{400, 400};
    camera.position_.Set(0, 0, 2);
    camera.LookAt(0, 0, 0);
    for (float x : {0.f, .3f}) {
        auto grip = scene.CreateChild<Haft>(Vec3{x, 0, 0}, Vec3{-x, 0, 2});
        grip->depth_drag_ = true;
        const Vec2 pivot{200 + 100 * x, 200};
        Check(grip->PointerDown(camera, size, pivot), "Head-on grip must remain pickable");
        grip->PointerMove(camera, size, {pivot.x_, pivot.y_ - 20});
        const auto& pos = grip->position_;
        Check(pos.z_ > .18f && std::abs(pos.x_ - x + pos.z_ * x / 2) < 1.e-5f,
              "Head-on drag departed from its normal");
        grip->Cancel();
        grip->Remove();
    }
    auto first = scene.CreateChild<Haft>();
    auto second = scene.CreateChild<Haft>();
    // Signed axial displacement must invert the perspective divide, including
    // a noncentral press, reverse handle and a delayed safe-limit correction.
    const glm::dvec2 extent(1280., 720.);
    const glm::dvec4 pivot(2., -3., 0., 40.);
    auto pixel = [&](glm::dvec4 h) {
        return glm::dvec2(h) / h.w * extent * glm::dvec2(.5, -.5);
    };
    for (double depth : {-.6, 0., .6}) {
        for (double sign : {-1., 1.}) {
            const auto direction = sign * glm::dvec4(.4, -.3, 0., depth);
            auto travel = AxisTravel::Project(pivot, direction, extent);
            Check(bool(travel), "project signed grip");
            const auto normal = glm::normalize(glm::dvec2(-travel->inverse_.y, travel->inverse_.x));
            for (double distance : {-35., -5., 0., 5., 35.}) {
                const auto delta = pixel(pivot + distance * direction) - pixel(pivot);
                Check(std::abs(travel->Distance(delta + normal * 11.) - distance) < 1.e-9,
                      "perspective handle tracks pointer and ignores lateral drift");
            }
            travel->Rebase(25.);
            const auto back = pixel(pivot + 24.999 * direction) - pixel(pivot + 25. * direction);
            Check(std::abs(travel->Distance(back) + .001) < 1.e-9, "precise return from drag stop");
        }
    }
    Check(!AxisTravel::Project({}, {}, extent) &&
              !AxisTravel::Project(pivot, pivot, extent), "reject unprojectable axis");
    const auto receding = AxisTravel::Project({0, 0, 0, 1}, {1, 0, 0, 1}, extent);
    Check(receding && receding->Distance({700., 0.}) > 1.e6, "no reversal past vanishing point");
    for (double sign : {-1., 1.}) {
        SurfaceGesture grip;
        grip.handle_capture_ = true;
        grip.initial_span_ = sign * .5;
        const auto span = -sign * .25;
        auto redraw = [&] {
            PlaceExtrusionHandles(*first, *second, {float(span), 0, 0}, {}, {1, 0, 0},
                                   {1, 0, 0}, grip.HandleSpan(span));
        };
        redraw();
        Check(first->Pick(camera, size, {float(200 + span * 100 + sign * 52), 200}) ==
                  ControlHandle::HAFT, "captured lever holds its side through zero");
        grip.handle_capture_ = false;
        redraw();
        Check(first->Pick(camera, size, {float(200 + span * 100 - sign * 52), 200}) ==
                  ControlHandle::HAFT, "released lever faces away from the other end");
    }
    for (float span : {0.f, .5f, -.5f}) {
        const float sign = span < 0.f ? -1.f : 1.f;
        PlaceExtrusionHandles(*first, *second, {span, 0, 0}, {}, {1, 0, 0}, {1, 0, 0}, span);
        for (bool focused : {false, true}) {
            auto pick = [&](float x) {
                return PickReverseEnd(*first, *second, camera, size, {x, 200}, focused);
            };
            Check(pick(200 - sign * 52) && pick(200 - sign * 25), "reverse knob and shaft");
            Check(
                !pick(200 + span * 100 + sign * 52) && !pick(200 - sign * 90),
                "forward end and passive guide");
            Check(pick(200) == (span != 0.f || focused), "coincident grip focus");
        }
        Check(
            second->PointerMove(camera, size, {200 - sign * 52, 200}) &&
                second->Hovered() == ControlHandle::HAFT &&
                second->PointerDown(camera, size, {200, 200}) && second->PointerUp(),
            "reverse end capture");
        second->PointerMove(camera, size, {20, 20});
    }
    PlaceExtrusionHandles(*first, *second, {}, {}, {0, 1, 0}, {0, 1, 0}, 0.);
    Check(
        PickReverseEnd(*first, *second, camera, size, {200, 252}, false), "head-on reverse lever");
    for (glm::vec2 axis : {glm::vec2(0, 1), glm::vec2(1, 0), glm::vec2(1, -1)}) {
        const auto label  = GuideLabel({200, 200}, axis, {400, 400});
        const auto normal = glm::normalize(glm::vec2(axis.y, -axis.x));
        Check(
            label && std::abs(glm::dot(*label + glm::vec2(49, 13) - glm::vec2(200), normal)) >
                glm::dot(glm::abs(normal), glm::vec2(49, 13)) + 10.f,
            "label clears both knobs");
    }
    // Measured 960 x 652 window, with a 260 point card on either side.
    for (float sign : {1.f, -1.f}) {
        Check(
            GuideLabel({328, 242}, {0, sign}, {652, 532}, {384, 140, 644, 442}).value().x + 98 < 384,
            "reverse distance visible beside right card");
        Check(
            GuideLabel({328, 242}, {0, sign}, {652, 532}, {62, 140, 322, 442}).value().x > 322,
            "forward distance visible beside left card");
    }
    // Desktop C 5, A 30, then pull through zero. The old below-pivot
    // readout crossed the preview edge at y=264 in dashboard coordinates.
    const glm::vec2 center{615, 208};
    const auto label = GuideLabel(center, {-7, -56}, {1292, 880}, {68, 596, 328, 817}, 45);
    Check(label && label->y + 26 < 246 && glm::distance(center,
              glm::clamp(center, *label, *label + glm::vec2(98, 26))) >= 44.99f,
          "round readout clears preview edge and dial");
    for (int angle = 0; angle < 360; angle += 5) {
        const float a = glm::radians(float(angle));
        const glm::vec2 axis{std::cos(a), std::sin(a)};
        for (float side : {-1.f, 1.f}) {
            const float x = side < 0 ? 60 : 384;
            const glm::vec2 pivot{352, 250};
            const auto pos = GuideLabel(pivot, axis, {704, 532}, {x, 95, x + 260, 408}, 45);
            Check(pos && (pos->x >= x + 266 || pos->x + 98 <= x - 6) &&
                      glm::distance(pivot, glm::clamp(pivot, *pos, *pos + glm::vec2(98, 26))) >= 44.99f,
                  "dial label avoids either side of command panel");
        }
    }
    Check(!GuideLabel({90, 80}, {0, 1}, {150, 160}, {}, 45) &&
              !GuideLabel({200, 180}, {0, 1}, {400, 400}, {0, 0, 400, 400}, 45),
          "do not obscure the grip when no label fits");
    first->Remove();
    second->Remove();
    {
        auto ball = scene.CreateChild<Haft>(Vec3{}, Vec3{1, 0, 0});
        ball->guide_ = ball->centered_ = true;
        ball->SetSize(21);
        for (float offset : {-20.f, 0.f, 20.f}) {
            ball->PointerMove(camera, size, {200 + offset, 200});
            Check(ball->Hovered() == ControlHandle::HAFT, "centered grip spans both directions");
            Check(ball->PointerDown(camera, size, {200 + offset, 200}) && ball->PointerUp(),
                  "both halves capture and release");
        }
        for (float offset : {-52.f, -36.f, 36.f, 52.f}) {
            ball->PointerMove(camera, size, {200 + offset, 200});
            Check(ball->Hovered() == ControlHandle::NONE, "ring cannot hit the ball stem");
        }
        ball->Remove();
    }
    for (bool guide : {false, true}) {
        const auto haft    = scene.CreateChild<Haft>(Vec3{}, Vec3{1, 0, 0});
        haft->guide_       = guide;
        const float extent = guide ? 52.f : 42.f;
        haft->SetSize(extent);
        Check(
            haft->PointerMove(camera, size, {200 + extent, 200}) &&
                haft->Hovered() == ControlHandle::HAFT,
            "tip hover");
        Check(
            !haft->PointerMove(camera, size, {220, 200}) && haft->Hovered() == ControlHandle::HAFT,
            "shaft stays hot");
        Check(
            haft->PointerMove(camera, size, {200 + extent + 25, 200}) &&
                haft->Hovered() == ControlHandle::NONE,
            "extension is not a hit");
        Check(
            haft->PointerDown(camera, size, {200, 200}) && haft->Active() == ControlHandle::HAFT &&
                haft->PointerUp() && haft->Active() == ControlHandle::NONE,
            "drag capture and release");
        haft->Remove();
    }
}

// The hub deck and its through bore have overlapping bounding boxes. A corner
// round remote from that bore must not prevent the clearance check. Removing
// its central opening or bending a trim through the bore must still fail.
void CheckBoreClearance(const CAD::Body& rounded) {
    const auto& shell = rounded.Shell();
    uint32_t    deck = 0, bore = 0;
    for (uint32_t i = 0; i < shell.faces_.size(); ++i) {
        if (auto wall = shell.geometry_->surfaces_[i].CylinderSupport()) {
            if (std::abs(wall->radius_ - 6.) < 1.e-8) {
                bore = i;
            }
        } else if (
            shell.faces_[i].size_ == 6 &&
            shell.faces_[i].plane_.origin_.z > shell.faces_[deck].plane_.origin_.z) {
            deck = i;
        }
    }
    auto clear = [&](const CAD::Boundary& candidate, size_t work = 65536) {
        return CAD::Detail::AxialSeparation(candidate, deck, bore, 1.e-9, work);
    };
    Check(deck && bore && clear(shell) && !clear(shell, 0), "clearance and exhausted budget");
    auto candidate               = shell;
    candidate.faces_[deck].size_ = 1;
    Check(!clear(candidate), "solid material cannot pass through the bore");
    candidate           = shell;
    auto g              = std::make_shared<CAD::TrimGeometry>(*shell.geometry_);
    candidate.geometry_ = g;
    const auto& loop    = shell.loops_[shell.faces_[deck].first_];
    bool        checked = false;
    for (uint32_t i = 0; i < loop.size_; ++i) {
        auto& curve = g->curves_[shell.uses_[loop.first_ + i].edge_];
        if (!curve || curve->Controls().size() != 3) {
            continue;
        }
        auto       cp     = curve->Controls();
        const auto a      = glm::dvec3(cp.front()) / cp.front().w;
        const auto b      = glm::dvec3(cp.back()) / cp.back().w;
        const auto wall   = g->surfaces_[bore].CylinderSupport();
        const auto center = wall->origin_ + wall->z_ * glm::dot(a - wall->origin_, wall->z_);
        // Quadratic Bezier with the original endpoints and midpoint on the axis.
        const std::array poles{
            glm::dvec4(a, 1.), glm::dvec4(2. * center - .5 * (a + b), 1.), glm::dvec4(b, 1.)};
        curve = CAD::Curve::Create(curve->Space(), poles);
        Check(curve && !clear(candidate), "interior crossing with both endpoints outside");
        checked = true;
        break;
    }
    Check(checked && clear(shell), "independent negative clearance trial");
}

void CheckStepEdits(
    const std::filesystem::path& file,
    bool                         flange,
    const std::filesystem::path& output) {
    auto imported = LoadModel(file);
    Check(bool(imported.exact_), "STEP stress sample");
    const auto& stock = *imported.exact_->surface_;
    Check(stock.pieces_.size() == 1, "one STEP part");
    const auto& part  = stock.pieces_.front();
    auto        solid = [](const SurfaceModel& m, unsigned id) -> const CAD::Body& {
        return std::get<CAD::Body>(m.exact_->shapes_[id]);
    };
    auto roundtrip = [&](const SurfaceVersion& version) {
        std::vector<ProjectPart> scene(1);
        scene[0].name_    = file.stem().string();
        scene[0].cage_    = version->cage_;
        scene[0].version_ = version;
        auto project      = output / (scene[0].name_ + "-trimmed.sr3d");
        Check(SaveProject(scene, project), "save edited STEP as project");
        auto loaded = LoadProject(project);
        Check(
            loaded && loaded->size() == 1 && loaded->front().version_ &&
                loaded->front().version_->surface_->history_ == version->surface_->history_,
            "reload STEP edit history");
        auto step = output / (scene[0].name_ + "-trimmed.step");
        Check(WriteSurface(*version->surface_, step), "export trimmed STEP solid");
        auto reopened = LoadModel(step);
        Check(
            reopened.exact_ &&
                reopened.exact_->surface_->pieces_.size() == version->surface_->pieces_.size(),
            "reimport trimmed STEP solid");
        double volume = 0.;
        for (const auto& p : reopened.exact_->surface_->pieces_) {
            volume += p.volume_;
        }
        for (const auto& p : version->surface_->pieces_) {
            volume -= p.volume_;
        }
        Check(std::abs(volume) < 1.e-5, "STEP roundtrip preserves volume");
    };
    auto section = [&](const SurfaceModel& source, int axis, double offset) {
        auto edit = EditSurface(source, {Tool::SLICE, Domain::BODY, 0, {0}, axis, offset});
        if (!edit) {
            std::cerr << file << " axis " << axis << " at " << offset << " after "
                      << source.history_.size() << " edits\n";
        }
        Check(edit && edit->surface_->pieces_.size() == 2, "both STEP fragments");
        const auto& result = *edit->surface_;
        const auto& a      = solid(result, 0);
        const auto& b      = solid(result, 1);
        Check(
            a.Shell().IsClosedManifold() && b.Shell().IsClosedManifold() &&
                std::abs(a.Volume() + b.Volume() - source.pieces_[0].volume_) < 1.e-5,
            "closed STEP fragments conserve volume");
        if (axis == 1 && offset == 3. && source.history_.empty()) {
            roundtrip(edit);
        }
        if (offset == 0. && axis == 0) {
            Check(bool(ReadSurface(*stock.source_, result.history_)), "replay STEP section");
        }
    };
    for (int axis = 0; axis < 3; ++axis) {
        for (double offset : {0., 1., -1., 3., -3.}) {
            section(stock, axis, offset);
        }
        if (axis < 2) {
            for (double offset : {5., -5., 7., -7., 10., -10., 14., -14.}) {
                section(stock, axis, offset);
            }
        }
        for (double offset : {-100., 100.}) {
            Check(
                !EditSurface(stock, {Tool::SLICE, Domain::BODY, 0, {0}, axis, offset}),
                "missed STEP section");
        }
    }
    int                   hits = 0, bevels = 0, seams = 0, smooth = 0;
    std::vector<uint32_t> perimeter;
    for (uint32_t j = 0; j < part.edges_.size(); ++j) {
        SurfaceOperation op{Tool::ROUND, Domain::EDGE, 0, {j}, 2, .25};
        auto             chain = TangentEdges(stock, op);
        if (!part.PickableEdge(j)) {
            Check(chain.empty() && !EditSurface(stock, op), "ignore cylinder chart seams");
            ++seams;
            continue;
        }
        if (!chain.empty()) {
            op.ids_ = chain;
        }
        auto test = EditSurface(stock, op);
        if (std::ranges::binary_search(part.tangent_joins_, j)) {
            Check(!test, "a tangent plane and cylinder have no sharp edge");
            ++smooth;
            continue;
        }
        Check(
            test && solid(*test->surface_, 0).Shell().IsClosedManifold() &&
                std::abs(test->surface_->pieces_[0].volume_ - part.volume_) > 1.e-6,
            "real STEP fillet at each pickable sharp edge");
        if (flange) {
            perimeter.push_back(j);
        }
        ++hits;
        if (!flange && j == 52) {
            CheckBoreClearance(solid(*test->surface_, 0));
            roundtrip(test);
        }
        if (j == 0 || j == 8 || (!flange && (j == 24 || j == 50 || j == 52 || j == 60))) {
            for (int k = 0; k < 3; ++k) {
                section(*test->surface_, k, 0.);
            }
            op.amount_ = 100.;
            Check(!EditSurface(stock, op), "oversized STEP round must not flip a wall");
        }
        op.amount_   = -.25;
        auto chamfer = EditSurface(stock, op);
        Check(
            chamfer && solid(*chamfer->surface_, 0).Shell().IsClosedManifold(),
            "real STEP chamfer at each sharp edge");
        ++bevels;
    }
    Check(
        hits == bevels && hits == (flange ? 20 : 80) && seams == (flange ? 2 : 4) &&
            smooth == (flange ? 8 : 0),
        "STEP edge coverage");
    if (flange) {
        SurfaceOperation all{Tool::ROUND, Domain::EDGE, 0, perimeter, 2, .5};
        auto             both = EditSurface(stock, all);
        Check(
            both && solid(*both->surface_, 0).Shell().IsClosedManifold() &&
                bool(ReadSurface(*stock.source_, both->surface_->history_)),
            "round four whole rims");
        roundtrip(both);
        all.ids_.pop_back();
        Check(!EditSurface(stock, all), "partial loop cannot commit the other loops");
    }
    Check(
        stock.history_.empty() && part.volume_ == solid(stock, 0).Volume(),
        "previews preserve stock");
}

// A STEP file carries the trimmed faces but no Sr3D blend history. Subsequent
// operations must not rely on the original sharp blank being available.
int CheckImportedCapEdits(const SurfaceModel& base, bool audit = false) {
    unsigned rows = 0, nativeFailures = 0;
    if (audit) {
        std::cout << "edge,side,axis,level_mm,expected_mm3,solid_mm3,sr3d_mm3\n"
                  << std::setprecision(14);
    }
    const double area     = 1600. - 25. * (1. - std::numbers::pi / 4.);
    auto         exchange = [](const SurfaceModel& model) {
        const auto& solid = std::get<CAD::Body>(model.exact_->shapes_[0]);
        std::string step;
        Check(CAD::SaveGeometry(solid, CAD::GeometryFormat::STEP, step), "write rounded STEP");
        auto result = ReadSurface(std::move(step));
        Check(result && result->surface_->history_.empty(), "read rounded STEP without history");
        return result;
    };
    auto verify = [&](const SurfaceVersion& version, double depth) -> const CAD::Body& {
        Check(version && version->surface_->pieces_.size() == 1, "single rounded STEP body");
        const auto& solid = std::get<CAD::Body>(version->surface_->exact_->shapes_[0]);
        Check(
            solid.Shell().IsClosedManifold() && solid.Counts().faces_ == 7 &&
                solid.Counts().edges_ == 15 && std::abs(solid.Volume() - area * depth) < 1.e-5,
            "rounded STEP topology and volume");
        unsigned cylinders = 0;
        for (uint32_t i = 0; i < solid.Counts().faces_; ++i) {
            if (auto wall = solid.ExactCylinderFace(i)) {
                Check(std::abs(wall->radius_ - 5.) < 1.e-7, "STEP radius preserved");
                ++cylinders;
            }
        }
        Check(cylinders == 1, "one analytic round wall");
        return solid;
    };
    auto exercise = [&](uint32_t edge, bool rotated) {
        auto round = EditSurface(base, {Tool::ROUND, Domain::EDGE, 0, {edge}, 2, 5.});
        Check(bool(round), "round before STEP export");
        if (rotated) {
            round = EditSurface(*round->surface_, {Tool::ROTATE, Domain::BODY, 0, {0}, 1, 27.});
            Check(bool(round), "rotate rounded STEP");
            round = EditSurface(*round->surface_, {Tool::ROTATE, Domain::BODY, 0, {0}, 0, -15.});
            Check(bool(round), "tilt rounded STEP");
            round = EditSurface(*round->surface_, {Tool::MOVE, Domain::BODY, 0, {0}, 2, 93.});
            Check(bool(round), "translate rounded STEP");
        }
        auto        imported = exchange(*round->surface_);
        const auto& raw      = verify(imported, 40.);
        if (rotated) {
            // The world plane cuts the tilted wall along an ellipse. Use
            // the actual SLICE command on imported geometry without blend history.
            std::optional<glm::dvec3> axis;
            glm::dvec3 line{};
            for (uint32_t i = 0; i < raw.Counts().faces_; ++i) {
                if (auto wall = raw.ExactCylinderFace(i)) {
                    axis = wall->axis_;
                    line = wall->axis_point_;
                }
            }
            Check(bool(axis), "tilted STEP axis");
            int d = 0;
            for (int i : {1, 2}) if (std::abs((*axis)[i]) > std::abs((*axis)[d])) d = i;
            const double cosine = std::abs((*axis)[d]);
            Check(cosine > .85 && cosine < .999, "transverse oblique plane");
            const double offset = 1.;
            auto cut = EditSurface(*imported->surface_, {Tool::SLICE, Domain::BODY, 0, {0}, d, offset});
            Check(cut && cut->surface_->pieces_.size() == 2, "split tilted STEP wall");
            auto replay = ReadSurface(*imported->surface_->source_, cut->surface_->history_);
            Check(replay && replay->surface_->pieces_.size() == 2, "replay oblique section");
            for (size_t i = 0; i < 2; ++i) {
                const auto& part = std::get<CAD::Body>(replay->surface_->exact_->shapes_[i]);
                const double expected = area * (20. + (i ? -offset : offset) / cosine);
                Check(part.Shell().IsClosedManifold() &&
                          std::abs(part.Volume() - expected) < 1.e-5, "oblique section volume");
                std::string step;
                Check(CAD::SaveGeometry(part, CAD::GeometryFormat::STEP, step), "write oblique STEP");
                auto read = ReadSurface(std::move(step));
                Check(read && read->surface_->pieces_.size() == 1 &&
                          std::abs(read->surface_->pieces_[0].volume_ - expected) < 1.e-5,
                      "reopen oblique STEP");
                const auto& loaded = std::get<CAD::Body>(read->surface_->exact_->shapes_[0]);
                const double level = raw.Centroid()[d] + offset;
                unsigned arcs = 0;
                for (size_t e = 0; e < loaded.Counts().edges_; ++e) {
                    auto curve = loaded.EdgeCurve(e);
                    if (!curve || curve->Kind() == CAD::EdgeKind::LINE) continue;
                    if (std::abs(loaded.Shell().EdgePoint(e, .5).value()[d] - level) > 1.e-7) continue;
                    for (double t : {0., .125, .5, .875, 1.}) {
                        auto point = loaded.Shell().EdgePoint(e, t).value();
                        Check(std::abs(point[d] - level) < 1.e-7 &&
                                  std::abs(glm::length(glm::cross(point - line, *axis)) - 5.) < 1.e-7,
                              "ellipse stays on original cylinder and section plane");
                    }
                    ++arcs;
                }
                Check(arcs == 1, "one analytic intersection curve");
                if (d == 2 && i && !audit) {
                    // The 3 mm strip reaches a sharp cap corner in three placements.
                    // Subtract the clipped tetrahedron using the Z components
                    // of the three rotated unit axes. The fourth has a rounded
                    // corner whose entire arc still clears the section.
                    const double testLevel = level + 3.;
                    const double x = std::sin(glm::radians(27.)) * std::cos(glm::radians(15.));
                    const double y = std::sin(glm::radians(15.));
                    double missing = 0.;
                    for (auto point : raw.Shell().vertices_) {
                        if (point[d] <= level || point[d] >= testLevel) continue;
                        const double h = testLevel - point[d];
                        missing += h * h * h / (6. * x * y * cosine);
                    }
                    auto nearCap = EditSurface(*read->surface_,
                        {Tool::SLICE, Domain::BODY, 0, {0}, d, testLevel - loaded.Centroid()[d]});
                    const double strip = 3. * area / cosine - missing;
                    Check(nearCap && nearCap->surface_->pieces_.size() == 2 &&
                              std::abs(nearCap->surface_->pieces_[0].volume_ - strip) < 1.e-5,
                          "3 mm section near tilted end cap");
                    const CAD::PlaneForm upper{{0., 0., testLevel}, {1., 0., 0.}, {0., 1., 0.}};
                    if (missing == 0.) {
                        auto native = CAD::SplitBody(loaded, upper);
                        Check(native && native->back_.size() == 1 && native->front_.size() == 1 &&
                                  native->back_[0].Shell().IsClosedManifold() &&
                                  native->front_[0].Shell().IsClosedManifold() &&
                                  std::abs(native->back_[0].Volume() - strip) < 1.e-5 &&
                                  std::abs(native->front_[0].Volume() - (expected - strip)) < 1.e-5,
                              "native trim clears quadratic rim despite middle pole");
                    }
                    const auto thinPart = SectionHalf(loaded, upper);
                    const auto remainder = SectionHalf(loaded, {upper.origin_, upper.dv_, upper.du_});
                    Check(thinPart && remainder && thinPart.Shell().IsClosedManifold() &&
                              remainder.Shell().IsClosedManifold() &&
                              std::abs(thinPart.Volume() - strip) < 1.e-5 &&
                              std::abs(remainder.Volume() - (expected - strip)) < 1.e-5,
                          "independent ruled wall fallback near cap");
                    auto opened = exchange(*nearCap->surface_);
                    Check(std::abs(opened->surface_->pieces_[0].volume_ - strip) < 1.e-5,
                          "reopen thin oblique strip");
                }
                // A 2 mm strip lies between both end caps for all tested placements.
                const double next = level + (i ? 2. : -2.) - loaded.Centroid()[d];
                const double thin = 2. * area / cosine;
                glm::dvec3 u{}, v{}, origin = loaded.Centroid();
                u[(d + 1) % 3] = v[(d + 2) % 3] = 1.;
                origin[d] += next;
                auto validate = [&](const CAD::Body& back, const CAD::Body& front) {
                    if (!back || !front || !back.Shell().IsClosedManifold() ||
                        !front.Shell().IsClosedManifold()) return -2.;
                    if (!(back.Centroid()[d] < origin[d] && front.Centroid()[d] > origin[d] &&
                          std::abs(back.Volume() + front.Volume() - expected) < 1.e-5 &&
                          glm::distance((back.Volume() * back.Centroid() +
                                         front.Volume() * front.Centroid()) / expected,
                                        loaded.Centroid()) < 1.e-7)) return -3.;
                    return (i ? back : front).Volume();
                };
                auto again = EditSurface(*read->surface_, {Tool::SLICE, Domain::BODY, 0, {0}, d, next});
                Check(again && again->surface_->pieces_.size() == 2, "second oblique section");
                const auto& shapes = again->surface_->exact_->shapes_;
                const double editor = validate(std::get<CAD::Body>(shapes[0]),
                                               std::get<CAD::Body>(shapes[1]));
                if (audit) {
                    auto pair = CAD::SplitBody(loaded, {origin, u, v});
                    double native = -1.;
                    if (pair && pair->back_.size() == 1 && pair->front_.size() == 1)
                        native = validate(pair->back_[0], pair->front_[0]);
                    ++rows;
                    nativeFailures += !(std::abs(native - thin) < 1.e-5);
                    std::cout << edge << ',' << i << ',' << d << ',' << origin[d] << ','
                              << thin << ',' << native << ',' << editor << '\n';
                }
                Check(std::abs(editor - thin) < 1.e-5, "second oblique cut on reopened STEP");
            }
        }
        if (audit) return;
        if (!rotated) {
            // SOLID-004. Split the circular wall of a history-free STEP, then
            // section each of the two trimmed pieces through its own center.
            const auto& blank = std::get<CAD::Body>(base.exact_->shapes_[0]);
            const auto mid = blank.Shell().EdgePoint(edge, .5).value();
            int along = 0;
            while (along < 3 && std::abs(mid[along]) > 19.) ++along;
            Check(along < 3, "rounded stock axis");
            for (int axis = 0; axis < 3; ++axis) {
                if (axis == along) continue;
                const double offset = std::copysign(18., mid[axis]) - raw.Centroid()[axis];
                auto parts = EditSurface(*imported->surface_,
                                         {Tool::SLICE, Domain::BODY, 0, {0}, axis, offset});
                Check(parts && parts->surface_->pieces_.size() == 2, "split imported roll");
                const double strip = 40. * (70. + .5 * (25. * std::acos(.6) - 12.));
                for (uint32_t id : {0u, 1u}) {
                    const double volume = (id == (mid[axis] > 0.)) ? strip : 40. * area - strip;
                    auto split = EditSurface(*parts->surface_,
                                             {Tool::SLICE, Domain::BODY, id, {id}, along, 0.});
                    Check(split && split->surface_->pieces_.size() == 3, "section trimmed roll");
                    auto replay = ReadSurface(*imported->surface_->source_, split->surface_->history_);
                    Check(replay && replay->surface_->history_ == split->surface_->history_ &&
                              replay->surface_->pieces_.size() == 3, "replay two STEP sections");
                    for (uint32_t j = 0; j < 3; ++j) {
                        const auto& part = std::get<CAD::Body>(replay->surface_->exact_->shapes_[j]);
                        const double expected = j == id || j == 2 ? volume / 2. : 40. * area - volume;
                        Check(part.Shell().IsClosedManifold() &&
                                  std::abs(part.Volume() - expected) < 1.e-5,
                              "replayed section volumes");
                        unsigned walls = 0;
                        for (uint32_t f = 0; f < part.Counts().faces_; ++f) {
                            if (auto wall = part.ExactCylinderFace(f)) {
                                Check(std::abs(wall->radius_ - 5.) < 1.e-7, "trimmed radius");
                                ++walls;
                            }
                        }
                        Check(walls == 1, "retain analytic roll after two sections");
                    }
                }
            }
        }
        unsigned    ends     = 0;
        for (uint32_t f = 0; f < raw.Counts().faces_; ++f) {
            auto cap = FacePlane(raw, f);
            if (!cap || raw.FaceEdges(f).size() != 5) {
                continue;
            }
            ++ends;
            auto press =
                EditSurface(*imported->surface_, {Tool::PUSH, Domain::FACE, 0, {f}, 2, 5.});
            const auto& after = verify(press, 45.);
            Check(
                glm::distance(after.Centroid(), raw.Centroid() + 2.5 * cap->normal_) < 1.e-7,
                "STEP cap outward direction");
            auto reverse =
                EditSurface(*press->surface_, {Tool::PUSH, Domain::FACE, 0, {f}, 2, -5.});
            Check(
                glm::distance(verify(reverse, 40.).Centroid(), raw.Centroid()) < 1.e-7,
                "reverse same STEP cap");
            auto replayed = ReadSurface(*imported->surface_->source_, reverse->surface_->history_);
            verify(replayed, 40.);
            const auto& steps = replayed->surface_->history_;
            Check(steps == reverse->surface_->history_ && steps.size() == 2 &&
                      steps[0].amount_ == 5. && steps[1].amount_ == -5.,
                  "SOLID-001 keep signed cap distances");
            auto reloaded = exchange(*press->surface_);
            verify(reloaded, 45.);
            Check(
                !EditSurface(*press->surface_, {Tool::PUSH, Domain::FACE, 0, {f}, 2, -45.}),
                "refuse zero remaining STEP depth");
            if (rotated) {
                // A local section parallel to the selected cap should produce
                // equal volumes even after a compound assembly placement.
                auto model = *reloaded->surface_->exact_;
                Check(
                    model.Slice(0, {after.Centroid(), cap->u_, cap->v_}) &&
                        model.shapes_.size() == 2,
                    "tilted STEP cap section");
                for (const auto& part : model.shapes_) {
                    const auto& half = std::get<CAD::Body>(part);
                    Check(
                        half.Shell().IsClosedManifold() &&
                            std::abs(half.Volume() - 22.5 * area) < 1.e-5,
                        "tilted STEP section halves");
                }
                continue;
            }
            for (int d = 0; d < 3; ++d) {
                auto cut =
                    EditSurface(*reloaded->surface_, {Tool::SLICE, Domain::BODY, 0, {0}, d, 0.});
                Check(
                    cut && cut->surface_->pieces_.size() == 2 &&
                        std::abs(
                            cut->surface_->pieces_[0].volume_ + cut->surface_->pieces_[1].volume_ -
                            45. * area) < 1.e-5,
                    "slice re-exported STEP prism");
                auto replay = ReadSurface(*reloaded->surface_->source_, cut->surface_->history_);
                Check(replay && replay->surface_->history_ == cut->surface_->history_ &&
                          replay->surface_->pieces_.size() == 2,
                      "SOLID-002 replay imported cut");
                for (size_t i = 0; i < 2; ++i) {
                    const auto& part = std::get<CAD::Body>(replay->surface_->exact_->shapes_[i]);
                    Check(part.Shell().IsClosedManifold() &&
                              std::abs(part.Volume() - cut->surface_->pieces_[i].volume_) < 1.e-5 &&
                              glm::distance(part.Centroid() - replay->surface_->origin_,
                                            cut->surface_->pieces_[i].center_) < 1.e-6,
                          "SOLID-002 replay preserves individual fragments");
                }
            }
        }
        Check(ends == 2, "two editable STEP caps");
    };
    for (uint32_t edge = 0; edge < 12; ++edge) {
        if (!audit) exercise(edge, false);
        exercise(edge, true);
    }
    if (!audit) return 0;
    std::cerr << rows << "/24 cases, Solid differences " << nativeFailures << ", Sr3D differences 0\n";
    return rows != 24 ? 2 : nativeFailures ? 1 : 0;
}

SurfaceVersion CheckConicFillet(const SurfaceModel& base) {
    SurfaceOperation op{Tool::CONIC, Domain::EDGE, 0, {0}, 2, 5., 3.};
    const auto       volume = [](double a, double b) {
        return 64000. - 40. * a * b * (1. - std::numbers::pi / 4.);
    };
    SurfaceDraft input;
    input.op_ = {Tool::CONIC, Domain::EDGE, 0, {0}, 2, 0., 0.};
    Check(!input.HasContactRing(), "zero distance does not expose a ratio ring");
    for (auto tool : {Tool::CONIC, Tool::ASYMMETRIC}) {
        SurfaceDraft linked;
        linked.op_ = {tool == Tool::CONIC ? Tool::ROUND : Tool::CHAMFER,
                      Domain::EDGE, 0, {0}, 2, 8.};
        Check(linked.HasContactRing() && linked.RingDistance() == 8., "linked ring distance");
        linked.BeginDimension(SurfaceDraft::kContactRing);
        Check(linked.dragging_ && linked.second_ && linked.op_.tool_ == tool &&
                  linked.op_.secondary_ == 8., "ring unlocks second contact");
        SurfaceDrag{8., true}.Apply(linked.op_, 4.655);
        auto changed = EditSurface(base, linked.op_);
        const double expected = tool == Tool::CONIC ? volume(8., 4.655) : 64000. - 160. * 4.655;
        Check(changed && std::abs(changed->surface_->pieces_[0].volume_ - expected) < 1.e-5 &&
                  linked.op_.amount_ == 8. && linked.RingDistance() == 4.655,
              "ring changes only second setback");
        linked.BeginDimension(SurfaceDraft::kContactGrip);
        Check(linked.drag_limit_ && !linked.second_, "ball takes over unequal contacts");
        linked.drag_limit_->Apply(linked.op_, 6.);
        Check(linked.op_.amount_ == 6. && linked.op_.secondary_ == 6. &&
                  linked.IndependentContacts() && EditSurface(base, linked.op_),
              "ball synchronizes distances without relocking fields");
        auto grip = input;
        grip.op_.tool_ = tool;
        grip.BeginDimension(SurfaceDraft::kContactGrip);
        Check(grip.dragging_ && grip.drag_limit_ && grip.drag_limit_->symmetric_ &&
                  !grip.symmetric_, "zero contact grip leaves fields unlocked");
        auto& drag = *grip.drag_limit_;
        drag.Apply(grip.op_, 5.);
        auto candidate = EditSurface(base, grip.op_);
        Check(candidate && !grip.WaitingForContact() && grip.op_.secondary_ == 5.,
              "first viewport movement builds both contacts");
        drag.anchor_ = 5.;
        drag.Apply(grip.op_, 65.);
        auto evaluate = [&](const auto& trial) { return EditSurface(base, trial); };
        auto [shape, limit] = drag.Recover(grip.op_, evaluate);
        Check(shape && limit && *limit >= 39.999 && *limit <= 40., "paired grip upper limit");
        drag.Apply(grip.op_, *limit + .001);
        Check(!evaluate(grip.op_), "paired grip limit is tight");
        drag.Apply(grip.op_, *limit - .1);
        Check(grip.SharedContactGrip() && evaluate(grip.op_), "paired grip reverses in one step");
        drag.Apply(grip.op_, .001);
        Check(bool(evaluate(grip.op_)), "paired grip minimum");
        grip.drag_limit_.reset();
        grip.dragging_ = false;
        grip.BeginDimension(1);
        grip.TypeDimension(3., true);
        Check(!grip.SharedContactGrip() && grip.op_.amount_ == .001,
              "direct entry leaves the opposite contact unchanged");
    }
    input.BeginDimension(0);
    input.TypeDimension(4., false);
    Check(input.WaitingForContact() && input.SecondaryGrip() && input.op_.secondary_ == 0.,
          "grip fills missing second contact");
    std::swap(input.op_.amount_, input.op_.secondary_);
    input.second_ = true;
    Check(!input.SecondaryGrip(), "grip fills missing first contact");
    input.BeginDimension('D');
    input.TypeDimension(5., false);
    Check(!input.WaitingForContact() && input.op_.secondary_ == 5. && input.op_.amount_ == 5.,
          "D drives both unlocked contacts");
    input.BeginDimension(1);
    input.TypeDimension(3., false);
    input.BeginDimension(0);
    input.TypeDimension(8., false);
    input.BeginDimension('C');
    Check(input.op_.tool_ == Tool::CONIC && input.op_.amount_ == 8. && input.op_.secondary_ == 3.,
          "C waits for a number without flattening independent contacts");
    input.TypeDimension(7., false);
    Check(input.op_.tool_ == Tool::ASYMMETRIC && SurfaceReadout(input.op_, true) == -7. &&
              SurfaceReadout(input.op_, false) == -7., "C edits both signed distances");
    auto cut = EditSurface(base, input.op_);
    Check(cut && std::abs(cut->surface_->pieces_[0].volume_ - 63020.) < 1.e-5,
          "C uses a straight chamfer");
    input.BeginDimension('D');
    input.TypeDimension(6., true);
    auto fillet = EditSurface(base, input.op_);
    Check(input.op_.tool_ == Tool::CONIC && fillet &&
              std::abs(fillet->surface_->pieces_[0].volume_ - volume(6., 6.)) < 1.e-5,
          "D restores unlocked conic contacts");
    SurfaceVersion version;
    for (uint32_t edge = 0; edge < 12; ++edge) {
        op.ids_ = {edge};
        version = EditSurface(base, op);
        Check(
            version && version->surface_->pieces_.size() == 1 &&
                std::abs(version->surface_->pieces_[0].volume_ - volume(5., 3.)) < 1.e-5,
            "independent contact distances on each box edge");
        const auto& solid = std::get<CAD::Body>(version->surface_->exact_->shapes_[0]);
        Check(
            solid.Shell().IsClosedManifold() && solid.Counts().faces_ == 7 &&
                solid.Counts().edges_ == 15,
            "conic section topology");
        SurfaceDraft draft;
        draft.op_ = op;
        draft.digits_ = "5";
        draft.SwapDistances();
        Check(draft.second_ && draft.digits_.empty() && draft.op_.amount_ == 3. &&
                  draft.op_.secondary_ == 5.,
              "swap follows the active setback");
        const auto other = EditSurface(base, draft.op_);
        draft.SwapDistances();
        Check(!draft.second_ && draft.op_ == op, "swap twice restores both contacts");
        draft.op_.tool_ = Tool::ASYMMETRIC;
        draft.SwapDistances();
        auto bevel = EditSurface(base, draft.op_);
        Check(bevel && draft.op_.amount_ == 3. && draft.op_.secondary_ == 5. &&
                  std::abs(bevel->surface_->pieces_[0].volume_ - 63700.) < 1.e-5,
              "swapped bevel retains both setbacks");
        draft.digits_ = "-";
        Check(!draft.CanSwapDistances(), "unfinished distance cannot swap");
        Check(
            other && glm::distance(
                         other->surface_->pieces_[0].center_,
                         version->surface_->pieces_[0].center_) > 1.e-5,
            "conic setbacks must change contact sides");
    }
    auto evaluate = [&](const SurfaceOperation& trial) { return EditSurface(base, trial); };
    for (bool second : {false, true}) {
        auto        trial = op;
        SurfaceDrag drag{second ? 3. : 5., second, false};
        drag.Apply(trial, 0.);
        Check(!evaluate(trial), "zero conic contact");
        drag.Apply(trial, -1.);
        Check(!evaluate(trial), "negative conic contact");
        auto [lowerShape, lower] = drag.Recover(trial, evaluate);
        Check(lowerShape && lower && *lower == .001, "SOLID-003 minimum conic setback");
        drag.Apply(trial, *lower - .001);
        Check(!evaluate(trial), "minimum conic step must be tight");
        drag.Apply(trial, 65.);
        Check(!evaluate(trial), "oversized conic contact");
        auto [shape, limit] = drag.Recover(trial, evaluate);
        Check(shape && limit && *limit == 40., "conic distance limit");
        drag.Apply(trial, *limit + .001);
        Check(!evaluate(trial), "conic beyond safe limit");
        drag.Apply(trial, 4.);
        const auto back = evaluate(trial);
        Check(
            back && std::abs(
                        back->surface_->pieces_[0].volume_ -
                        volume(second ? 5. : 4., second ? 4. : 3.)) < 1.e-5,
            "independent conic drag after limit");
    }
    return version;
}

SurfaceVersion CheckFaceExtrusion(const SurfaceModel& base) {
    SurfaceOperation op{Tool::EXTRUDE, Domain::FACE, 0, {0}, 2, 5., 2.};
    const auto&      faces = base.pieces_[0].planes_;
    {
        auto taper = op;
        taper.amount_ = 20.;
        taper.secondary_ = 0.;
        SurfaceDraft entry;
        entry.op_ = taper;
        entry.BeginDimension(1);
        entry.TypeDimension(10., false);
        Check(entry.op_.secondary_ == -10. && SurfaceReadout(entry.op_, true) == 10.,
              "second endpoint uses the same coordinate axis");
        entry.ToggleSymmetry();
        Check(SurfaceReadout(entry.op_, true) == -20., "linked endpoints mirror each other");
        entry.ToggleSymmetry();
        Check(SurfaceReadout(entry.op_, true) == 10., "unlink restores endpoint");
        auto wall = taper;
        wall.extrude_wall_ = -24.;
        Check(!EditSurface(base, wall), "collapsed wall refused");
        SurfaceDrag thickness{};
        thickness.parameter_ = SurfaceDrag::Parameter::WALL;
        auto [tube, limit] = thickness.Recover(wall, [&](const auto& trial) {
            return EditSurface(base, trial);
        });
        Check(tube && limit && *limit > -20. && *limit < -19.99 &&
                  tube->surface_->history_.back().extrude_wall_ == *limit,
              "wall stops before inner loop collapse");
        taper.extrude_draft_ = 60.;
        Check(!EditSurface(base, taper), "reject collapsed draft");
        SurfaceDrag slope{};
        slope.parameter_ = SurfaceDrag::Parameter::DRAFT;
        auto [safe, stop] = slope.Recover(taper, [&](const auto& trial) {
            return EditSurface(base, trial);
        });
        Check(safe && stop && *stop >= 44.99 && *stop < 45. &&
                  safe->surface_->history_.back().extrude_draft_ == *stop,
              "draft stops before apex with the displayed angle");
        taper.extrude_draft_ = -90.;
        Check(!EditSurface(base, taper), "reject infinite draft");
    }
    {
        auto pair = op;
        pair.amount_ = 8.;
        pair.secondary_ = 0.;
        const auto added = 40. * 40. * 8. * std::sqrt(2.);
        for (uint32_t a = 0; a < faces.size(); ++a) {
            for (uint32_t b = 0; b < faces.size(); ++b) {
                if (a == b) continue;
                pair.ids_ = {a, b};
                auto tools = SurfaceTools(base, pair);
                Check(std::ranges::find(tools, Tool::EXTRUDE) != tools.end(), "multi-face E");
                const auto sum = faces[a]->normal_ + faces[b]->normal_;
                Check(!EditSurface(base, pair), "different normals require Individual");
                if (glm::length(sum) < 1.e-8) {
                    Check(!ExtrudeRegions(base, pair, {ExtrudeMode::NEW_BODY, {}, false, true}),
                          "opposite normals need a direction");
                    continue;
                }
                for (bool join : {false, true}) {
                    RegionExtrusion options;
                    options.individual_ = true;
                    if (join) {
                        options.mode_ = ExtrudeMode::UNION;
                        options.targets_ = {0};
                    }
                    auto result = ExtrudeRegions(base, pair, options);
                    Check(result && result->surface_->pieces_.size() == (join ? 1 : 2),
                          join ? "join adjacent sweeps to stock" : "one connected sweep");
                    const auto& history = result->surface_->history_;
                    const auto expected = added + (join ? 64000. : 0.);
                    Check(std::abs(result->surface_->pieces_.back().volume_ - expected) < 1.e-6 &&
                              history[base.history_.size()].extrude_axis_ == glm::normalize(sum),
                          "shared diagonal and sweep volume");
                    auto replay = ReadSurface(*base.source_, history);
                    Check(replay && std::abs(replay->surface_->pieces_.back().volume_ - expected) < 1.e-6,
                          "replay corner sweep");
                }
            }
        }
    }
    {
        // Plasticity reference: 100 cm cube, top and -Y side, D 20 cm.
        auto cube = EditSurface(base, {Tool::SCALE, Domain::BODY, 0, {0}, 2, 25.});
        Check(bool(cube), "reference size cube");
        SurfaceOperation corner{Tool::EXTRUDE, Domain::FACE, 0, {}, 2, 200.};
        const auto& planes = cube->surface_->pieces_[0].planes_;
        for (uint32_t i = 0; i < planes.size(); ++i)
            if (planes[i] && (planes[i]->normal_.z > .99 || planes[i]->normal_.y < -.99))
                corner.ids_.push_back(i);
        Check(corner.ids_.size() == 2, "reference top and side");
        for (uint32_t id = 0; id < planes.size(); ++id) {
            SurfaceDraft face;
            face.op_ = {Tool::EXTRUDE, Domain::FACE, 0, {id}, 2, 0.};
            face.StartFaceExtrusion(*cube->surface_);
            auto& mode = face.extrusion_;
            Check(mode.automatic_ && mode.targets_ == std::vector<uint32_t>{0}, "auto target");
            for (double distance : {200., -200., 200.}) {
                SurfaceDrag{}.Apply(face.op_, distance);
                mode.Resolve(*cube->surface_, face.op_);
                const bool cut = distance < 0.;
                Check(mode.mode_ == (cut ? ExtrudeMode::CUT : ExtrudeMode::UNION),
                      "auto operation follows signed travel");
                auto result = ExtrudeRegions(*cube->surface_, face.op_, mode);
                Check(result && result->surface_->pieces_.size() == 1, "source remains one body");
                const auto& piece = result->surface_->pieces_[0];
                double area = 0.;
                for (auto value : piece.areas_) area += value;
                Check(std::abs(piece.volume_ / 1000. - (cut ? 800000. : 1200000.)) < .0005 &&
                          std::abs(area / 100. - (cut ? 52000. : 68000.)) < .0005 &&
                          glm::distance(piece.center_, distance * .5 * planes[id]->normal_) < 1.e-6,
                      "reference automatic volume, surface area and center shift");
                const auto& history = result->surface_->history_;
                Check(history.back().tool_ == (cut ? Tool::CUT : Tool::UNION), "resolved history");
                auto replay = ReadSurface(*cube->surface_->source_, history);
                Check(replay && std::abs(replay->surface_->pieces_[0].volume_ - piece.volume_) < .001,
                      "automatic replay");
            }
            face.op_.extrude_axis_ = -planes[id]->normal_;
            mode.Resolve(*cube->surface_, face.op_);
            Check(mode.mode_ == ExtrudeMode::CUT, "positive distance on reversed axis cuts");
            face.op_.extrude_axis_.reset();
            face.op_.amount_ = 0.;
            face.op_.secondary_ = 200.;
            mode.Resolve(*cube->surface_, face.op_);
            Check(mode.mode_ == ExtrudeMode::CUT, "reverse handle cuts");
            face.op_.amount_ = 200.;
            mode.Resolve(*cube->surface_, face.op_);
            Check(mode.mode_ == ExtrudeMode::UNION, "symmetric travel adds material");
            face.PickExtrudeTarget(0, false);
            face.op_.amount_ = -100.;
            mode.Resolve(*cube->surface_, face.op_);
            Check(!mode.automatic_ && mode.mode_ == ExtrudeMode::UNION, "manual choice persists");
        }
        for (auto [angle, end, volume, area, z] : {
                 std::array{10., 0., 186225.481, 26476.068, 109.756},
                 std::array{-10., 0., 214437.798, 29870.250, 110.227},
                 std::array{10., 100., 89710.566, 21793.109, 114.938},
                 std::array{10., -100., 289793.476, 31327.137, 104.462}}) {
            auto taper = corner;
            taper.ids_ = {planes[corner.ids_[0]]->normal_.z > .99 ? corner.ids_[0] : corner.ids_[1]};
            taper.secondary_ = -end;
            taper.extrude_draft_ = angle;
            auto result = EditSurface(*cube->surface_, taper);
            Check(result && result->surface_->pieces_.size() == 2, "drafted reference body");
            if (angle > 0. && end == 0.) {
                auto wall = taper;
                wall.extrude_draft_ = 0.;
                wall.extrude_wall_ = 50.;
                RegionExtrusion automatic{ExtrudeMode::UNION, {0}, false, false, true};
                automatic.Resolve(*cube->surface_, wall);
                Check(automatic.mode_ == ExtrudeMode::NEW_BODY, "rim contact keeps separate bodies");
                auto tube = ExtrudeRegions(*cube->surface_, wall, automatic);
                Check(tube && tube->surface_->pieces_.size() == 2, "thin extrusion fixture");
                const auto& part = tube->surface_->pieces_[1];
                double area = 0.;
                for (auto a : part.areas_) area += a;
                Check(std::abs(part.volume_ / 1000. - 42000.) < 1.e-6 &&
                          std::abs(area / 100. - 21000.) < 1.e-6 &&
                          std::abs(part.center_.z - 600.) < 1.e-6, "Plasticity wall properties");
                auto sloped = wall;
                sloped.extrude_draft_ = 10.;
                auto sleeve = EditSurface(*cube->surface_, sloped);
                Check(sleeve && sleeve->surface_->pieces_.size() == 2, "drafted wall fixture");
                const auto& side = sleeve->surface_->pieces_.back();
                area = 0.;
                for (auto a : side.areas_) area += a;
                Check(std::abs(side.volume_ / 1000. - 41246.870) < .00051 &&
                          std::abs(area / 100. - 20623.435) < .00051 &&
                          std::abs(50. + side.center_.z / 10. - 109.884) < .00051,
                      "Plasticity wall uses perpendicular thickness");
                wall.secondary_ = 100.;
                auto across = EditSurface(*cube->surface_, wall);
                Check(across && across->surface_->pieces_.size() == 2, "two-sided outward tube");
                const auto& span = across->surface_->pieces_.back();
                area = 0.;
                for (auto a : span.areas_) area += a;
                Check(std::abs(span.volume_ / 1000. - 63000.) < 1.e-6 &&
                          std::abs(area / 100. - 29400.) < 1.e-6 &&
                          std::abs(span.center_.z - 550.) < 1.e-6, "Plasticity wall across support");
                wall.secondary_ = 0.;
                wall.extrude_wall_ = -50.;
                automatic.Resolve(*cube->surface_, wall);
                Check(automatic.mode_ == ExtrudeMode::UNION, "inset contact joins at the base");
                auto attached = ExtrudeRegions(*cube->surface_, wall, automatic);
                Check(attached && attached->surface_->pieces_.size() == 1 &&
                          std::abs(attached->surface_->pieces_[0].volume_ / 1000. - 1038000.) < 1.e-6,
                      "automatic inset tube union");
                auto inward = EditSurface(*cube->surface_, wall);
                Check(inward && inward->surface_->pieces_.size() == 2, "inward extrusion fixture");
                const auto& inset = inward->surface_->pieces_[1];
                area = 0.;
                for (auto a : inset.areas_) area += a;
                Check(std::abs(inset.volume_ / 1000. - 38000.) < 1.e-6 &&
                          std::abs(area / 100. - 19000.) < 1.e-6 &&
                          std::abs(inset.center_.z - 600.) < 1.e-6, "Plasticity inward wall");
                auto joined = ExtrudeRegions(*cube->surface_, taper, {ExtrudeMode::UNION, {0}});
                Check(joined && joined->surface_->pieces_.size() == 1 &&
                          std::abs(joined->surface_->pieces_[0].volume_ / 1000. - 1.e6 - volume) < .00051,
                      "drafted extrusion joins the source face");
            }
            const auto& piece = result->surface_->pieces_.back();
            double sum = 0.;
            for (auto a : piece.areas_) sum += a;
            Check(std::abs(piece.volume_ / 1000. - volume) < .00051 &&
                      std::abs(sum / 100. - area) < .00051 &&
                      std::abs(50. + piece.center_.z / 10. - z) < .00051,
                  "Plasticity draft volume area and centroid");
        }
        for (bool join : {false, true}) {
            RegionExtrusion options{ExtrudeMode::NEW_BODY, {}, false, true};
            if (join) {
                options.mode_ = ExtrudeMode::UNION;
                options.targets_ = {0};
            }
            auto result = ExtrudeRegions(*cube->surface_, corner, options);
            Check(result && result->surface_->pieces_.size() == (join ? 1 : 2), "reference body count");
            const auto& piece = result->surface_->pieces_.back();
            double area = 0.;
            for (auto face : piece.areas_) area += face;
            Check(std::abs(piece.volume_ / 1000. - (join ? 1282842.712 : 282842.712)) < .0005,
                  "reference volume in cubic cm");
            Check(std::abs(area / 100. - (join ? 69656.854 : 49656.854)) < .0005,
                  "reference area in square cm");
        }
    }
    for (uint32_t i = 0; i < faces.size(); ++i) {
        op.ids_  = {i};
        auto ext = EditSurface(base, op);
        Check(
            ext && ext->surface_->pieces_.size() == 2 &&
                std::abs(ext->surface_->pieces_[1].volume_ - 11200.) < 1.e-6 &&
                glm::distance(ext->surface_->pieces_[1].center_, faces[i]->normal_ * 21.5) < 1.e-6,
            "E extrudes both ways on each outward normal");
        const auto& plane = *faces[i];
        for (bool second : {false, true}) {
            SurfaceDraft inward;
            inward.op_ = {Tool::EXTRUDE, Domain::FACE, 0, {i}, 2, 0.};
            const SurfaceDrag grip{0., second};
            grip.Apply(inward.op_, second ? 80. : -80.);
            inward.StartFaceExtrusion(base);
            auto evaluate = [&](const SurfaceOperation& trial) -> SurfaceVersion {
                auto options = inward.extrusion_;
                options.Resolve(base, trial);
                if (options.mode_ != ExtrudeMode::CUT) return {};
                return ExtrudeRegions(base, trial, options);
            };
            Check(!evaluate(inward.op_), "full removal cannot replace the active body");
            const auto [safe, limit] = grip.Recover(inward.op_, evaluate);
            Check(safe && limit && std::abs(*limit - (second ? 39.999 : -39.999)) < 1.e-8 &&
                      std::abs(safe->surface_->pieces_[0].volume_ - 1.6) < 1.e-6,
                  "auto cut stops before erasing the body");
            grip.Apply(inward.op_, *limit + (second ? -.001 : .001));
            auto back = evaluate(inward.op_);
            Check(back && std::abs(back->surface_->pieces_[0].volume_ - 3.2) < 1.e-6,
                  "automatic cut immediately reverses from the safe edge");
        }
        const auto start = plane.origin_ - base.origin_;
        for (double sign : {-1., 1.}) {
            SurfaceDraft draft;
            draft.op_ = op;
            draft.engaged_ = true;
            draft.candidate_ = ext;
            const auto delta = 3. * plane.u_ + sign * 4. * plane.normal_;
            Check(draft.BeginExtrudePick(ExtrudePick::FREE) && draft.PickExtrusion(base, start) &&
                      draft.PickExtrusion(base, start) && draft.extrude_bad_pick_ &&
                      draft.PickExtrusion(base, start + plane.u_) && draft.extrude_bad_pick_ &&
                      draft.candidate_ == ext && draft.op_ == op, "retain preview on degenerate direction");
            Check(draft.PickExtrusion(base, start + delta) && !draft.PickingExtrusion() &&
                      draft.running_ && !draft.candidate_ && draft.op_.amount_ == 5. &&
                      draft.op_.secondary_ == 2. && draft.op_.extrude_axis_ == delta / 5.,
                  "free extrusion from two anchors");
            auto directed = EditSurface(base, draft.op_);
            Check(directed && directed->surface_->pieces_.size() == 2 &&
                      std::abs(directed->surface_->pieces_[1].volume_ - 8960.) < 1.e-6 &&
                      glm::distance(directed->surface_->pieces_[1].center_,
                                    plane.normal_ * 20. + .3 * delta) < 1.e-6,
                  "oblique face prism volume and centroid");
            draft.running_ = false;
            draft.candidate_ = directed;
            const auto before = draft.op_;
            Check(draft.BeginExtrudePick(ExtrudePick::PIVOT) && draft.PickExtrusion(base, start + plane.v_) &&
                      draft.extrude_pivot_ == start + plane.v_ && draft.op_ == before &&
                      draft.candidate_ == directed && !draft.running_, "pivot does not change topology");
            Check(draft.BeginExtrudePick(ExtrudePick::FREE) && draft.PickExtrusion(base, start) &&
                      draft.BeginExtrudePick(ExtrudePick::NONE) && !draft.extrude_start_ &&
                      draft.op_ == before && draft.candidate_ == directed, "cancel preserves direction");
            Check(draft.BeginExtrudePick(ExtrudePick::RESET) && !draft.extrude_pivot_ &&
                      draft.op_ == op && draft.running_, "return to support normal");
            draft.ToggleSymmetry();
            Check(draft.BeginExtrudePick(ExtrudePick::FREE) && draft.PickExtrusion(base, start) &&
                      draft.PickExtrusion(base, start + 2. * delta) &&
                      draft.op_.amount_ == 10. && draft.op_.secondary_ == 10.,
                  "free direction updates both symmetric extents");
            draft.ToggleSymmetry();
            Check(draft.op_.secondary_ == 2., "restore independent reverse extent");
            draft.op_ = op;
            draft.op_.extrude_axis_ = plane.u_;
            Check(!EditSurface(base, draft.op_), "no flat prism");
            draft.op_.extrude_axis_ = delta;
            Check(!EditSurface(base, draft.op_), "reject nonunit direction");
            draft.op_.extrude_axis_ = -plane.normal_;
            auto reverse = EditSurface(base, draft.op_);
            Check(reverse && glm::distance(reverse->surface_->pieces_[1].center_,
                                             plane.normal_ * 18.5) < 1.e-6,
                  "axis reversed along support normal");
        }
    }
    SurfaceDraft linked;
    linked.op_     = {Tool::EXTRUDE, Domain::FACE, 0, {0}, 2, 2., 3.};
    linked.second_ = true;
    linked.ToggleSymmetry();
    Check(
        linked.symmetric_ && !linked.second_ && linked.op_.secondary_ == 2. &&
            linked.unlinked_distance_ == 3.,
        "preserve independent extrusion distance");
    SurfaceDrag{2., false, true}.Apply(linked.op_, 4.);
    auto chain = EditSurface(base, linked.op_);
    Check(
        chain && std::abs(chain->surface_->pieces_[1].volume_ - 12800.) < 1.e-6,
        "linked extrusion uses equal depths");
    linked.ToggleSymmetry();
    Check(
        !linked.symmetric_ && linked.op_.secondary_ == 3. && linked.op_.amount_ == 4.,
        "unlink restores reverse distance only");
    auto unlinked = EditSurface(base, linked.op_);
    Check(
        unlinked && std::abs(unlinked->surface_->pieces_[1].volume_ - 11200.) < 1.e-6,
        "unlinked geometry restores independent extent");
    for (auto version : {chain, unlinked}) {
        auto replay = ReadSurface(*base.source_, version->surface_->history_);
        Check(
            replay && std::abs(
                          replay->surface_->pieces_[1].volume_ -
                          version->surface_->pieces_[1].volume_) < 1.e-6,
            "replay effective extrusion depth");
    }
    op.ids_    = {0};
    op.amount_ = -2.;
    Check(!EditSurface(base, op), "coincident extrusion ends");
    auto [thin, edge] = SurfaceDrag{5.}.Recover(op, [&](const auto& test) {
        return EditSurface(base, test);
    });
    Check(thin && edge && std::abs(*edge + 1.999) < 1.e-8, "drag to coincident face limit");
    op.amount_ = 5.;
    op.secondary_     = -5.;
    auto [back, stop] = SurfaceDrag{2., true}.Recover(
        op, [&](const auto& test) { return EditSurface(base, test); });
    Check(
        back && stop && std::abs(*stop + 4.999) < 1.e-8 &&
            std::abs(back->surface_->pieces_[1].volume_ - 1.6) < 1.e-6,
        "reverse drag preserves first distance at coincidence");
    op.secondary_ = 2.;
    op.amount_    = 0.;
    auto reverse  = EditSurface(base, op);
    Check(
        reverse && std::abs(reverse->surface_->pieces_[1].volume_ - 3200.) < 1.e-6,
        "reverse-only face extrusion");
    auto subtract = ExtrudeRegions(base, op, {ExtrudeMode::CUT, {0}});
    Check(
        subtract && std::abs(subtract->surface_->pieces_[0].volume_ - 60800.) < 1.e-6,
        "cut inward on face");
    op.amount_    = 5.;
    op.secondary_ = 0.;
    auto join     = ExtrudeRegions(base, op, {ExtrudeMode::UNION, {0}});
    Check(
        join && std::abs(join->surface_->pieces_[0].volume_ - 72000.) < 1.e-6,
        "join outward on face");
    for (auto kind : {Tool::CYLINDER, Tool::TUBE, Tool::BORE}) {
        bool bore  = kind == Tool::BORE;
        auto stock = EditSurface(base, {kind, Domain::BODY, 0, {0}, 2, bore ? 3. : 20.});
        Check(bool(stock), "round extrusion stock");
        op.piece_          = bore ? 0 : 1;
        const auto& planes = stock->surface_->pieces_[op.piece_].planes_;
        auto        cap =
            std::ranges::find_if(planes, [](const auto& p) { return p && p->normal_.z > .99; });
        Check(cap != planes.end(), "round top cap");
        op.ids_    = {uint32_t(cap - planes.begin())};
        auto shape = EditSurface(*stock->surface_, op);
        auto area  = bore ? 1600. - 9. * std::numbers::pi
                          : (kind == Tool::TUBE ? 36. : 100.) * std::numbers::pi;
        Check(
            shape && std::abs(shape->surface_->pieces_.back().volume_ - area * 5.) < 1.e-5,
            bore                 ? "extruded bore keeps hole"
            : kind == Tool::TUBE ? "extruded annulus"
                                 : "extruded cylinder cap");
        auto oblique = op;
        oblique.extrude_axis_ = glm::dvec3(.6, 0., .8);
        auto directedCap = EditSurface(*stock->surface_, oblique);
        Check(directedCap && std::abs(directedCap->surface_->pieces_.back().volume_ - area * 4.) < 1.e-5,
              bore ? "directed bore" : kind == Tool::TUBE ? "directed tube" : "directed cylinder");

    }
    SurfaceDraft d;
    d.op_ = {Tool::ROUND, Domain::EDGE, 0, {0}};
    Check(BlendShortcut(d, 'C', false) == Tool::CHAMFER, "C distance");
    d.op_.tool_   = Tool::CHAMFER;
    d.op_.amount_ = 5.;
    Check(BlendShortcut(d, 'A', false) == Tool::ANGLED, "A angle");
    // Linked grip measured on a 100 cm box. Keep the signed distances in mm
    // on this smaller 40 mm fixture and check geometry on both sides of zero.
    for (uint32_t edge = 0; edge < 12; ++edge) {
        auto grip = d;
        grip.op_.ids_ = {edge};
        grip.op_.amount_ = 30.;
        Check(grip.SignedBlendGrip() && grip.GripValue(false) == -30.,
              "explicit chamfer starts on negative side");
        grip.BeginDimension(SurfaceDraft::kContactGrip);
        Check(grip.op_.tool_ == Tool::ROUND && grip.op_.amount_ == -30.,
              "ball adopts signed law without changing shape");
        SurfaceDrag drag{grip.GripValue(false)};
        for (double value : {0., 21.918, -13.058}) {
            drag.Apply(grip.op_, value);
            Check(grip.GripValue(false) == value && LinkedSetback(base, grip.op_) == value,
                  "linked distances track signed ball");
            if (!value) {
                Check(!grip.HasContactRing() && !grip.op_.HasExtent(), "zero is a sharp edge");
                continue;
            }
            const auto result = EditSurface(base, grip.op_);
            const double area = value * value * (value < 0 ? .5 : 1. - std::numbers::pi / 4.);
            const double expected = 64000. - 40. * area;
            Check(result && std::abs(result->surface_->pieces_[0].volume_ - expected) < 1.e-5,
                  "crossing zero switches between arc and bevel");
            const auto replay = ReadSurface(*base.source_, result->surface_->history_);
            Check(replay && std::abs(replay->surface_->pieces_[0].volume_ - expected) < 1.e-5,
                  "signed ball replay preserves blend type");
        }
        grip.BeginDimension(SurfaceDraft::kContactRing);
        Check(grip.op_.tool_ == Tool::ASYMMETRIC && grip.op_.secondary_ == 13.058 &&
                  grip.op_.amount_ == 13.058 && !grip.SignedBlendGrip(),
              "ring unlocks the correct side after crossing back");
    }
    // The bevel introduces two 135 degree sections. Their ball travels
    // sin(22.5 degrees) per setback unit, not the right-angle scale.
    {
        auto bevel = EditSurface(base, d.op_);
        Check(bool(bevel), "sloped grip fixture");
        const auto& model = *bevel->surface_;
        const auto& part = model.pieces_.at(0);
        int sloped = 0;
        for (size_t i = 0; i < part.edges_.size(); ++i) {
            const auto frame = BlendGripFrame(model, 0, i);
            Check(bool(frame), "planar bevel edge has a grip frame");
            if (std::abs(frame->projection_ - std::sqrt(.5)) < 1.e-6) continue;
            const auto& edge = part.edges_[i];
            const auto mid = .5f * (edge.front() + edge.back());
            const auto delta = frame->Pivot(mid, -4.) - mid;
            Check(std::abs(glm::length(delta) - 4. * std::sin(std::numbers::pi / 8.)) < 1.e-5 &&
                      glm::dot(delta, mid - glm::vec3(part.center_)) < 0.f &&
                      std::abs(glm::dot(delta, glm::normalize(edge.back() - edge.front()))) < 1.e-5f,
                  "135 degree grip follows the inward section bisector");
            ++sloped;
        }
        Check(sloped == 2, "both new bevel edges have oblique support");
    }
    for (double start : {-5., 5.}) {
        auto trial = d.op_;
        trial.tool_ = Tool::ROUND;
        SurfaceDrag drag{start};
        drag.Apply(trial, start > 0 ? -65. : 65.);
        auto evaluate = [&](const SurfaceOperation& op) { return EditSurface(base, op); };
        auto [shape, limit] = drag.Recover(trial, evaluate);
        Check(shape && limit && *limit * start < 0., "cross-zero overshoot keeps new law");
        const double tick = std::copysign(.001, *limit);
        drag.Apply(trial, *limit + tick);
        Check(!evaluate(trial), "opposite limit is the last valid tick");
        drag.Apply(trial, *limit - tick);
        Check(bool(evaluate(trial)), "first return tick is valid");
    }
    d.op_.tool_      = Tool::ANGLED;
    d.op_.secondary_ = 30.;
    const auto linkedSide = LinkedSetback(base, d.op_);
    Check(linkedSide && std::abs(*linkedSide + 5. / std::sqrt(3.)) < 1.e-9 &&
              SurfaceReadout(d.op_, false) == -5. && SurfaceReadout(d.op_, true) == 30.,
          "signed setbacks preserve angle and kernel magnitudes");
    // Plasticity C 30, A 30: keep the ratio within this capture, then
    // synchronize both unlocked contacts on the next ball drag.
    for (uint32_t edge = 0; edge < 12; ++edge) {
        auto held = d;
        held.op_.ids_ = {edge};
        held.op_.amount_ = 18.397;
        held.candidate_ = EditSurface(base, held.op_);
        held.BeginDimension(SurfaceDraft::kContactGrip, &base);
        Check(held.dragging_ && held.drag_limit_ && held.drag_limit_->contacts_ &&
                  held.drag_limit_->anchor_ == 18.397, "angle drag stores accepted start");
        auto& drag = *held.drag_limit_;
        drag.Apply(held.op_, 0.);
        Check(!held.op_.HasExtent() && !held.HasContactRing(), "angle reaches sharp edge");
        drag.Apply(held.op_, -16.033);
        const double b = 16.033 / std::sqrt(3.);
        Check(held.op_.tool_ == Tool::CONIC && held.GripValue(false) == -16.033 &&
                  std::abs(held.op_.secondary_ - b) < 1.e-9, "crossing keeps angle ratio");
        auto rounded = EditSurface(base, held.op_);
        const double v = 64000. - 40. * 16.033 * b * (1. - std::numbers::pi / 4.);
        Check(rounded && std::abs(rounded->surface_->pieces_[0].volume_ - v) < 1.e-5,
              "crossed angle creates elliptical section");
        auto replay = ReadSurface(*base.source_, rounded->surface_->history_);
        Check(replay && std::abs(replay->surface_->pieces_[0].volume_ - v) < 1.e-5,
              "crossed angle replay");
        auto next = held;
        next.dragging_ = false;
        next.drag_limit_.reset();
        next.BeginDimension(SurfaceDraft::kContactGrip, &base);
        next.drag_limit_->Apply(next.op_, -19.489);
        Check(next.op_.tool_ == Tool::ASYMMETRIC && next.op_.amount_ == 19.489 &&
                  next.SharedContactGrip() && EditSurface(base, next.op_),
              "new conic capture crosses to unlocked equal bevel");
        next.dragging_ = false;
        next.drag_limit_.reset();
        next.BeginDimension(SurfaceDraft::kContactGrip, &base);
        next.drag_limit_->Apply(next.op_, -3.);
        Check(next.op_.tool_ == Tool::CONIC && next.op_.amount_ == 3. &&
                  next.SharedContactGrip(), "unlocked bevel crosses back to conic");
        drag.Apply(held.op_, 5.);
        Check(held.op_.tool_ == Tool::ANGLED && held.op_.secondary_ == 30. &&
                  held.GripValue(false) == 5., "return during same capture restores angle");
        if (edge != 0) continue;
        drag.Apply(held.op_, -65.);
        auto evaluate = [&](const auto& op) { return EditSurface(base, op); };
        auto [safe, limit] = drag.Recover(held.op_, evaluate);
        Check(safe && limit && *limit < -16., "signed angle overshoot finds conic limit");
        auto back = held.op_;
        drag.Apply(back, *limit - .001);
        Check(!evaluate(back), "signed conic outer tick");
        drag.Apply(back, *limit + .001);
        Check(evaluate(back) && !drag.Matches(held.op_, back, *limit),
              "reversing one tick rejects late limit");
    }
    auto dial = d;
    dial.op_.amount_ = 8.;
    Check(dial.HasContactRing() && dial.RingDistance() == 30. && !dial.SecondaryGrip(),
          "angle ring owns degrees and ball owns distance");
    dial.BeginDimension(SurfaceDraft::kContactRing);
    Check(dial.second_ && dial.dragging_ && dial.op_.tool_ == Tool::ANGLED,
          "ring keeps the angle law");
    for (double angle : {60., 30.}) {
        SurfaceDrag{30., true}.Apply(dial.op_, angle);
        auto offset = LinkedSetback(base, dial.op_);
        Check(offset && std::abs(*offset + 8. * std::tan(glm::radians(angle))) < 1.e-9,
              "angle mode follows the second distance");
    }
    Check(dial.UseSetbacks(base) && std::abs(dial.op_.secondary_ - 8. / std::sqrt(3.)) < 1.e-9,
          "start second distance scrub at actual contact");
    auto cancelled = dial;
    cancelled.op_.secondary_ = 4.619;
    Check(cancelled.RestoreSetbackAngle() && cancelled.op_.tool_ == Tool::ANGLED &&
              cancelled.op_.secondary_ == 30., "cancel restores original angle without rounding");
    SurfaceDrag{dial.op_.secondary_, true}.Apply(dial.op_, 6.);
    Check(!dial.RestoreSetbackAngle(), "changed side keeps exact millimeter edit");
    auto editedSide = EditSurface(base, dial.op_);
    Check(editedSide && dial.op_.tool_ == Tool::ASYMMETRIC && dial.op_.amount_ == 8. &&
              std::abs(editedSide->surface_->pieces_[0].volume_ - 63040.) < 1.e-5,
          "direct side edit changes distance without treating it as degrees");
    auto angled      = EditSurface(base, d.op_);
    Check(
        angled && std::abs(angled->surface_->pieces_[0].volume_ - (64000. - 500. / std::sqrt(3.))) <
                      1.e-5,
        "5 by 30 degrees chamfer volume");
    // Reproduce the desktop drag, including the last usable tick and the return stroke.
    for (uint32_t edge = 0; edge < 12; ++edge) {
        auto trial = d.op_;
        trial.ids_ = {edge};
        for (double angle : {42.582, 82.874, 70.174}) {
            trial.secondary_ = angle;
            const auto result = EditSurface(base, trial);
            const double expected = 64000. - 500. * std::tan(glm::radians(angle));
            Check(result && result->surface_->pieces_.size() == 1 &&
                      std::abs(result->surface_->pieces_[0].volume_ - expected) < 1.e-5,
                  "angled chamfer drag volume");
            auto replay = ReadSurface(*base.source_, result->surface_->history_);
            Check(replay && std::abs(replay->surface_->pieces_[0].volume_ - expected) < 1.e-5,
                  "angled chamfer drag replay");
        }
        trial.secondary_ = 82.875;
        Check(!EditSurface(base, trial), "angle tick beyond adjacent face");
    }
    Check(BlendShortcut(d, 'D', false) == Tool::ROUND, "D returns to fillet");
    auto sides = ChamferParameter(base, d.op_, Tool::ASYMMETRIC);
    Check(sides && std::abs(*sides - 5. / std::sqrt(3.)) < 1.e-9, "30 degree offset");
    for (auto tool : {Tool::CHAMFER, Tool::ASYMMETRIC, Tool::ANGLED}) {
        auto small = d.op_;
        small.tool_ = tool;
        small.amount_ = .001;
        small.secondary_ = tool == Tool::ANGLED ? 30. : tool == Tool::ASYMMETRIC ? 5. : 0.;
        const auto edited = EditSurface(base, small);
        Check(bool(edited), tool == Tool::CHAMFER ? "minimum chamfer" :
                            tool == Tool::ASYMMETRIC ? "minimum asymmetric" : "minimum angled");
    }
    auto twin = d.op_;
    twin.tool_ = Tool::ASYMMETRIC;
    twin.secondary_ = *sides;
    const auto converted = EditSurface(base, twin);
    Check(converted && std::abs(converted->surface_->pieces_[0].volume_ -
          angled->surface_->pieces_[0].volume_) < 1.e-7, "chamfer mode preserves volume");
    const auto degrees = ChamferParameter(base, twin, Tool::ANGLED);
    Check(degrees && std::abs(*degrees - 30.) < 1.e-9, "two offsets to angle");
    Check(ChamferParameter(base, d.op_, Tool::ANGLED) == 30., "repeated A retains angle");
    auto round = EditSurface(base, {Tool::ROUND, Domain::EDGE, 0, {0}, 2, 5.});
    Check(bool(round), "filleted stock");
    const auto& stock = *round->surface_;
    const auto& body  = std::get<CAD::Body>(stock.exact_->shapes_[0]);
    unsigned    mixed = 0;
    for (uint32_t i = 0; i < stock.pieces_[0].planes_.size(); ++i) {
        if (!stock.pieces_[0].planes_[i] || body.FaceEdges(i).size() != 5) {
            continue;
        }
        auto         solid = EditSurface(stock, {Tool::EXTRUDE, Domain::FACE, 0, {i}, 2, 5., 2.});
        const double area  = 1600. - 25. * (1. - std::numbers::pi / 4.);
        Check(
            solid && std::abs(solid->surface_->pieces_.back().volume_ - 7. * area) < 1.e-5,
            "extrude rounded planar cap");
        for (double offset : {5., -5., -40., -41.}) {
            const auto push = EditSurface(stock, {Tool::PUSH, Domain::FACE, 0, {i}, 2, offset});
            if (offset <= -40.) {
                Check(!push, "no inverted rounded prism");
                continue;
            }
            Check(
                push && push->surface_->pieces_.size() == 1 &&
                    std::abs(push->surface_->pieces_.front().volume_ - (40. + offset) * area) <
                        1.e-5,
                "push rounded planar cap");
            auto replay = ReadSurface(*stock.source_, push->surface_->history_);
            Check(
                replay && std::abs(
                              replay->surface_->pieces_.front().volume_ -
                              push->surface_->pieces_.front().volume_) < 1.e-6,
                "replay rounded prism push");
            const auto& moved = std::get<CAD::Body>(replay->surface_->exact_->shapes_[0]);
            unsigned    ends  = 0;
            for (uint32_t j = 0; j < moved.Counts().faces_; ++j) {
                if (!FacePlane(moved, j) || moved.FaceEdges(j).size() != 5) {
                    continue;
                }
                const auto next =
                    EditSurface(*replay->surface_, {Tool::PUSH, Domain::FACE, 0, {j}, 2, -offset});
                Check(
                    next && std::abs(next->surface_->pieces_.front().volume_ - 40. * area) < 1.e-5,
                    "push again after replay");
                ++ends;
            }
            Check(ends == 2, "both caps remain editable");
            for (int axis = 0; axis < 3; ++axis) {
                auto cut =
                    EditSurface(*replay->surface_, {Tool::SLICE, Domain::BODY, 0, {0}, axis, 0.});
                Check(
                    cut && cut->surface_->pieces_.size() == 2 &&
                        std::abs(
                            cut->surface_->pieces_[0].volume_ + cut->surface_->pieces_[1].volume_ -
                            moved.Volume()) < 1.e-5,
                    "slice pushed prism");
            }
        }
        ++mixed;
    }
    Check(mixed == 2, "both filleted caps");
    auto evaluate = [&](const SurfaceOperation& trial) { return EditSurface(base, trial); };
    for (auto tool : {Tool::ROUND, Tool::CHAMFER, Tool::SLICE, Tool::PUSH, Tool::ANGLED}) {
        bool angle = tool == Tool::ANGLED;
        bool push = tool == Tool::PUSH;
        bool slice = tool == Tool::SLICE;
        SurfaceOperation trial{tool, slice ? Domain::BODY : push ? Domain::FACE : Domain::EDGE,
                               0, {0}, 2, angle ? 5. : push ? -65. : 65., angle ? 95. : 0.};
        SurfaceDrag drag{angle ? 30. : push ? -2. : 2., angle, false};
        Check(!evaluate(trial), "overshoot rejected by exact edit");
        auto [shape, limit] = drag.Recover(trial, evaluate);
        Check(shape && limit && std::abs(*limit) > std::abs(drag.anchor_), "bounded pointer edit");
        auto newer = trial;
        drag.Apply(newer, drag.Value(trial) * 1.5);
        Check(drag.Matches(trial, newer, *limit), "reuse overshoot while dragging further");
        drag.Apply(newer, *limit * .9);
        Check(!drag.Matches(trial, newer, *limit), "late preview cannot override drag back");
        newer.ids_ = {1};
        Check(!drag.Matches(trial, newer, *limit), "boundary belongs to one selection");
        drag.Apply(trial, *limit + (push ? -.001 : .001));
        Check(!evaluate(trial), "next drag tick crosses boundary");
        drag.Apply(trial, *limit * .8);
        Check(bool(evaluate(trial)), "return from boundary");
    }
    return reverse;
}

SurfaceVersion CheckPickedCut(const SurfaceModel& base) {
    using P = glm::dvec3;
    SurfaceOperation line{Tool::LINE};
    line.plane_ = PrincipalPlane(PlaneSource::XY, base.origin_);
    auto stroke = [&](const SurfaceModel& m, glm::dvec2 a, glm::dvec2 b) {
        line.path_   = {a, b};
        auto drawing = EditSurface(m, line);
        Check(bool(drawing), "cut stroke");
        return drawing;
    };
    auto             start = stroke(base, {-10, 0}, {10, 0});
    SurfaceOperation op{Tool::SLICE, Domain::BODY, 0, {0}};
    auto&            cut = op.cut_.emplace();
    cut.tools_           = {{0}};
    Check(!EditSurface(*start->surface_, op), "short stroke cannot silently extend");
    cut.extend_   = true;
    auto extended = EditSurface(*start->surface_, op);
    Check(
        extended && extended->surface_->pieces_.size() == 2 &&
            std::abs(extended->surface_->pieces_[0].volume_ - 32000.) < 1.e-6 &&
            start->surface_->pieces_.size() == 1 && start->surface_->history_.size() == 1,
        "E retries from the original solid");
    cut.direction_ = P(1, 0, 0);
    Check(!EditSurface(*start->surface_, op), "edge-on screen cut");
    cut.direction_ = P(0, 0, 2);
    Check(!EditSurface(*start->surface_, op), "invalid screen vector");
    cut.direction_ = glm::normalize(P(0, 1, 2));
    auto tilted    = EditSurface(*start->surface_, op);
    Check(
        tilted && tilted->surface_->pieces_.size() == 2 &&
            std::abs(tilted->surface_->pieces_[0].center_.z) > 1.,
        "screen-space section");
    cut.direction_.reset();
    cut.extend_ = false;
    auto full   = stroke(base, {-20, 0}, {20, 0});
    Check(bool(EditSurface(*full->surface_, op)), "exact width finite cutter");
    cut.direction_ = glm::normalize(P(1, 0, 2));
    Check(!EditSurface(*full->surface_, op), "oblique finite stroke misses cap corners");
    cut.direction_.reset();
    for (double y : {20., -20., 20.1}) {
        auto miss = stroke(base, {-30, y}, {30, y});
        Check(!EditSurface(*miss->surface_, op), "tangent or missed cut");
    }
    auto both = stroke(*full->surface_, {0, -25}, {0, 25});
    SurfaceDraft pick;
    pick.op_ = {Tool::MOVE, Domain::BODY, 0, {0}};
    pick.BeginCut(*both->surface_);
    Check(
        pick.picking_tools_ && pick.Selected() && !pick.candidate_ && !pick.running_,
        "preselected body waits for a cutter");
    Check(
        pick.PickCut(*both->surface_, Domain::AUTO, 0, 0, true, false) && pick.running_ &&
            !pick.CanCutByAxis(*both->surface_),
        "curve accepted as a body cutter");
    pick.candidate_ = EditSurface(*both->surface_, pick.op_);
    pick.running_   = false;
    Check(
        pick.candidate_ && SurfaceContext(pick) == Command::SURFACE_ACCEPT,
        "right click accepts a computed result");
    Check(
        pick.PickCut(*both->surface_, Domain::AUTO, 0, 1, true, true) && pick.running_ &&
            !pick.candidate_ && pick.op_.cut_->tools_.size() == 2,
        "shift picks on original model");
    pick.RemoveCutPick();
    Check(pick.op_.cut_->tools_.size() == 1 && pick.running_, "backspace removes last cutter");
    pick.CancelCut();
    Check(
        !pick.Active() && pick.op_.domain_ == Domain::BODY &&
            pick.op_.ids_ == std::vector<uint32_t>{0},
        "escape restores preselection");
    pick.Clear();
    pick.curve_ = InspectCurve(*both->surface_, 0);
    pick.BeginCut(*both->surface_);
    Check(
        !pick.picking_tools_ && !pick.Selected() && pick.op_.cut_->tools_.size() == 1,
        "preselected stroke is the cutter in C");
    pick.BeginCut(*both->surface_, true);
    Check(
        pick.CuttingCurves() && pick.picking_tools_ && pick.op_.cut_->tools_.empty() &&
            pick.op_.ids_ == std::vector<uint32_t>{0},
        "preselected stroke is target in C C");
    Check(
        !pick.PickCut(*both->surface_, Domain::AUTO, 0, 0, true, false),
        "cannot select target wire twice");
    Check(
        pick.PickCut(*both->surface_, Domain::AUTO, 0, 1, true, false) &&
            EditSurface(*both->surface_, pick.op_),
        "pick second wire for split");
    pick.CancelCut();
    Check(pick.curve_ && pick.curve_->id_ == 0, "restore inspected wire");
    cut.tools_.push_back({1});
    auto quarters = EditSurface(*both->surface_, op);
    Check(
        quarters && quarters->surface_->pieces_.size() == 4 &&
            std::ranges::all_of(
                quarters->surface_->pieces_,
                [](const auto& p) { return std::abs(p.volume_ - 16000.) < 1.e-6; }),
        "second cutter affects both descendants");
    cut.tools_[1] = {0};
    Check(!EditSurface(*both->surface_, op), "duplicate cutter");
    cut.tools_[1] = {8};
    Check(!EditSurface(*both->surface_, op), "stale cutter");
    auto disjoint = stroke(*full->surface_, {60, -25}, {60, 25});
    cut.tools_[1] = {1};
    Check(!EditSurface(*disjoint->surface_, op), "one miss cannot commit a partial cut");
    op.domain_ = Domain::AUTO;
    Check(!EditSurface(*both->surface_, op), "self cut");
    cut.tools_ = {{1}};
    auto split = EditSurface(*both->surface_, op);
    Check(
        split && split->surface_->curves_.size() == 3 && split->surface_->pieces_.size() == 1 &&
            split->surface_->curves_[1] == both->surface_->curves_[1],
        "C C splits a curve while preserving the cutter");
    auto endpoint = stroke(*full->surface_, {20, -25}, {20, 25});
    Check(!EditSurface(*endpoint->surface_, op), "no zero-length tail at endpoint");
    auto shortTool = stroke(*full->surface_, {4, 2}, {4, 9});
    Check(!EditSurface(*shortTool->surface_, op), "bounded wire miss");
    cut.extend_ = true;
    Check(bool(EditSurface(*shortTool->surface_, op)), "extend wire through target");
    cut.extend_ = false;
    line.plane_->origin_.z += 6.;
    auto above = stroke(*full->surface_, {0, -25}, {0, 25});
    Check(!EditSurface(*above->surface_, op), "skew lines without projection");
    cut.direction_ = P(0, 0, 1);
    auto screen    = EditSurface(*above->surface_, op);
    Check(screen && screen->surface_->curves_.size() == 3, "projected wire cut");
    line.plane_->origin_.z -= 6.;
    cut.direction_.reset();
    SurfaceOperation ring{Tool::CENTER_CIRCLE};
    ring.plane_ = line.plane_;
    ring.path_  = {
        {0, 0},
        {6, 0}
    };
    auto circle = EditSurface(base, ring);
    Check(bool(circle), "circle for cut");
    auto diameter = stroke(*circle->surface_, {0, -25}, {0, 25});
    auto halves   = EditSurface(*diameter->surface_, op);
    Check(
        halves && halves->surface_->curves_.size() == 3,
        "closed cut merges both sides of parameter seam");
    for (int i : {0, 2}) {
        auto arc = InspectCurve(*halves->surface_, i);
        Check(
            arc && arc->length_ && std::abs(*arc->length_ - 6. * std::numbers::pi) < 1.e-6,
            "two exact half circles");
    }
    op.domain_ = Domain::BODY;
    cut.tools_ = {{0}};
    auto plug  = EditSurface(*circle->surface_, op);
    Check(
        plug && plug->surface_->pieces_.size() == 2 &&
            std::abs(plug->surface_->pieces_[1].volume_ - 1440. * std::numbers::pi) < 1.e-6,
        "cylindrical cut retains the core");
    auto pair = EditSurface(base, {Tool::COPY, Domain::BODY, 0, {0}, 0, 20.});
    Check(pair && pair->surface_->pieces_.size() == 2, "second body");
    auto& faces = pair->surface_->pieces_[1].planes_;
    auto  x     = std::ranges::find_if(
        faces, [](const auto& face) { return face && face->normal_.x < -.99; });
    Check(x != faces.end(), "cutter face");
    cut.tools_ = {
        {uint32_t(x - faces.begin()), 1}
    };
    cut.extend_ = true;
    auto face   = EditSurface(*pair->surface_, op);
    Check(
        face && face->surface_->pieces_.size() == 3 &&
            std::abs(face->surface_->pieces_[0].volume_ - 32000.) < 1.e-5,
        "support face cut");
    op.ids_ = {0, 1};
    Check(!EditSurface(*pair->surface_, op), "target cannot also supply a face");
    auto wide      = stroke(*pair->surface_, {-30, 2}, {55, 2});
    cut.tools_     = {{0}};
    cut.direction_ = P(0, 0, 1);
    auto batch     = EditSurface(*wide->surface_, op);
    Check(batch && batch->surface_->pieces_.size() == 4, "one cutter and two solid targets");
    return batch;
}

void CheckEdgeAndSlice(const SurfaceModel& cube) {
    const double before = cube.pieces_[0].volume_;
    SurfaceDraft draft;
    draft.op_      = {Tool::SLICE, Domain::BODY, 0, {0}};
    draft.engaged_ = true;
    Check(draft.Active() && draft.op_.HasExtent(), "zero offset starts a cut");
    draft.engaged_ = false;
    Check(!draft.Active(), "cancel returns to passive selection");
    draft.op_.tool_ = Tool::ROUND;
    Check(!draft.op_.HasExtent(), "no zero radius fillet");
    for (int axis = 0; axis < 3; ++axis) {
        auto moved = EditSurface(cube, {Tool::MOVE, Domain::BODY, 0, {0}, axis, 93.});
        Check(bool(moved), "translate before slice");
        for (double offset : {0., 7.5, -7.5, 19.5, -19.5, 20., -25.}) {
            SurfaceOperation cut{Tool::SLICE, Domain::BODY, 0, {0}, axis, offset};
            auto             split = EditSurface(*moved->surface_, cut);
            if (std::abs(offset) >= 20.) {
                Check(!split, "outside or flush slice refused");
                continue;
            }
            Check(split && split->surface_->pieces_.size() == 2, "two cut fragments");
            const auto& pieces = split->surface_->pieces_;
            Check(
                std::abs(pieces[0].volume_ + pieces[1].volume_ - before) < 1.e-6 &&
                    std::abs(pieces[0].volume_ - (20. + offset) * 1600.) < 1.e-6,
                "cut orientation and volume");
            if (!offset) {
                Check(
                    bool(ReadSurface(*cube.source_, split->surface_->history_)),
                    "replay central cut");
            }
        }
    }
    std::vector<uint32_t> all;
    for (uint32_t i = 0; i < cube.pieces_[0].edges_.size(); ++i) {
        all.push_back(i);
        SurfaceOperation blend{Tool::ROUND, Domain::EDGE, 0, {i}};
        Check(TangentEdges(cube, blend) == blend.ids_, "no propagation across sharp corners");
        for (double radius : {1., -1., 50., 3.5}) {
            blend.amount_ = radius;
            auto result   = EditSurface(cube, blend);
            if (radius > 40.) {
                Check(!result, "oversize fillet");
                continue;
            }
            const auto area = radius * radius * (radius > 0. ? 1. - std::numbers::pi / 4. : .5);
            Check(
                result && result->surface_->pieces_[0].faces_ == 7 &&
                    std::abs(result->surface_->pieces_[0].volume_ - (before - 40. * area)) < .01,
                "single-edge fillet/chamfer and recovery");
        }
    }
    Check(all.size() == 12, "box edge count");
    auto rounded = EditSurface(cube, {Tool::ROUND, Domain::EDGE, 0, all, 2, 3.});
    Check(
        rounded && rounded->surface_->pieces_[0].faces_ == 26, "three-edge blends on all corners");
    auto verifyCut = [&](const SurfaceModel& source, uint32_t id, int axis, double offset) {
        auto split = EditSurface(source, {Tool::SLICE, Domain::BODY, id, {id}, axis, offset});
        if (!split) {
            std::cerr << "split failed axis=" << axis << " offset=" << offset
                      << " volume=" << source.pieces_[id].volume_ << '\n';
        }
        Check(
            split && split->surface_->pieces_.size() == source.pieces_.size() + 1,
            "cut returns both halves of curved part");
        const auto& first  = split->surface_->pieces_[id];
        const auto& second = split->surface_->pieces_.back();
        const auto& blank  = source.pieces_[id];
        const auto  plane  = blank.CutCenter(axis, offset);
        Check(
            first.center_[axis] < plane[axis] && second.center_[axis] > plane[axis] &&
                std::abs(first.volume_ + second.volume_ - blank.volume_) < 1.e-5,
            "opposite sides and conserved material");
        if (!offset) {
            Check(
                std::abs(first.volume_ - second.volume_) < 1.e-5 &&
                    bool(ReadSurface(*source.source_, split->surface_->history_)),
                "replay equal halves of curved part");
        }
    };
    for (int axis = 0; axis < 3; ++axis) {
        for (double offset : {-7., 0., 4.5}) {
            verifyCut(*rounded->surface_, 0, axis, offset);
        }
    }
    auto first = EditSurface(cube, {Tool::ROUND, Domain::EDGE, 0, {0}, 2, 3.});
    Check(bool(first), "first round");
    int repeat = 0;
    for (uint32_t i = 0; i < first->surface_->pieces_[0].edges_.size(); ++i) {
        const auto& edge = first->surface_->pieces_[0].edges_[i];
        if (edge.size() != 2 || glm::length(edge[1] - edge[0]) < 39.99f) {
            continue;
        }
        SurfaceOperation next{Tool::ROUND, Domain::EDGE, 0, {i}, 2, 2.};
        auto             another = EditSurface(*first->surface_, next);
        if (another) {
            Check(
                another->surface_->pieces_[0].volume_ < first->surface_->pieces_[0].volume_ &&
                    bool(ReadSurface(*cube.source_, another->surface_->history_)),
                "sequential blend and project replay");
            ++repeat;
        }
    }
    Check(repeat == 7, "all seven untrimmed edges can be rounded in a second edit");
    for (auto kind : {Tool::CYLINDER, Tool::TUBE}) {
        auto tube = EditSurface(cube, {kind, Domain::BODY, 0, {0}, 2, 20.});
        Check(bool(tube), "round wall");
        auto&       source = *tube->surface_;
        const auto& piece  = source.pieces_.back();
        const auto  ids =
            ConvertSurfaceSelection(source, {Tool::MOVE, Domain::BODY, 1, {1}}, Domain::EDGE);
        Check(ids.size() == (kind == Tool::TUBE ? 8 : 4), "do not select artificial seams");
        for (uint32_t id = 0; id < piece.edges_.size(); ++id) {
            SurfaceOperation blend{Tool::ROUND, Domain::EDGE, 1, {id}, 2, .5};
            auto             chain = TangentEdges(source, blend);
            if (!piece.PickableEdge(id)) {
                Check(chain.empty() && !EditSurface(source, blend), "reject an artificial seam");
                continue;
            }
            Check(chain.size() == 2, "expand circular rim over the two native charts");
            blend.ids_ = chain;
            Check(bool(EditSurface(source, blend)), "fillet with tangent propagation on both rims");
        }
        for (int axis = 0; axis < 3; ++axis) {
            for (double offset : {0., 2.5, -4.5}) {
                verifyCut(source, 1, axis, offset);
            }
        }
    }
    for (std::string text : {"-", ".", "-."}) {
        draft.digits_ = text;
        Check(!draft.CompleteNumber(), "partial number cannot commit a center cut");
    }
    for (std::string text : {"", "0", "-.5", "4."}) {
        draft.digits_ = text;
        Check(draft.CompleteNumber(), "complete numeric entry");
    }
    auto clone = EditSurface(cube, {Tool::COPY, Domain::BODY, 0, {0}, 0, 70.});
    Check(bool(clone), "disjoint cutter");
    SurfaceOperation miss{
        Tool::CUT, Domain::BODY, 0, {0, 1},
           2, 1.
    };
    for (bool slice : {false, true}) {
        miss.slice_ = slice;
        Check(
            !EditSurface(*clone->surface_, miss) && clone->surface_->pieces_.size() == 2,
            "a missed cut must not silently consume a tool");
    }
    miss.slice_ = false;
    auto old    = clone->surface_->history_;
    old.push_back(miss);
    Check(bool(ReadSurface(*cube.source_, old)), "older no-op subtraction still replays");
    auto touching = EditSurface(*clone->surface_, {Tool::MOVE, Domain::BODY, 1, {1}, 0, -30.});
    Check(touching && !EditSurface(*touching->surface_, miss), "mere contact removes no material");
    auto inside = EditSurface(*clone->surface_, {Tool::MOVE, Domain::BODY, 1, {1}, 0, -32.});
    auto retry  = inside ? EditSurface(*inside->surface_, miss) : SurfaceVersion{};
    Check(
        retry && retry->surface_->pieces_.size() == 1 &&
            std::abs(retry->surface_->pieces_[0].volume_ - 60800.) < 1.e-5,
        "move missed cutter into work and retry");
    auto distant = EditSurface(*inside->surface_, {Tool::COPY, Domain::BODY, 0, {0}, 0, -70.});
    miss.ids_.push_back(2);
    Check(
        distant && !EditSurface(*distant->surface_, miss) && distant->surface_->pieces_.size() == 3,
        "a second, missed cutter survives a partial hit");
    auto moved = EditSurface(*distant->surface_, {Tool::MOVE, Domain::BODY, 2, {2}, 0, 32.});
    auto both  = moved ? EditSurface(*moved->surface_, miss) : SurfaceVersion{};
    Check(
        both && both->surface_->pieces_.size() == 1 &&
            std::abs(both->surface_->pieces_[0].volume_ - 57600.) < 1.e-5,
        "both cutters hit after repositioning the second one");
    Check(cube.history_.empty() && cube.pieces_[0].volume_ == before, "source survives previews");
}

void CheckCircularInput(const SketchPlane& plane) {
    SurfaceOperation op{Tool::CENTER_CIRCLE};
    op.path_ = {
        {0., 0.}
    };
    StrokeInput input;
    input.values_[0] = "20";
    auto at          = [&] { return CircularTarget(op, input, plane, {4, 3, 0}); };
    auto circle      = at();
    Check(
        circle && circle->arc_ && std::abs(glm::length(circle->arc_->radial_) - 10.) < 1.e-9,
        "typed diameter is not a radius");
    op.tool_ = Tool::CENTER_ARC;
    op.path_.push_back({10., 0.});
    input = {};
    for (auto degrees : {270., -270., 45., -45.}) {
        input.values_[1] = std::to_string(degrees);
        auto arc         = at();
        Check(
            arc && arc->arc_ && std::abs(glm::degrees(arc->arc_->sweep_) - degrees) < 1.e-8,
            "signed center arc sweep");
    }
    for (auto text : {"-", "0", "360", "-361", "nan", "inf"}) {
        input.values_[1] = text;
        Check(!at(), "invalid angle must not create a curve");
    }
    op.tool_ = Tool::THREE_CIRCLE;
    input = {};
    input.values_[0] = "9";
    Check(!at(), "circle too small for chord");
    input.values_[0] = "12";
    Check(bool(at()), "recover by correcting diameter");
    ArcTurn turn;
    for (int sign : {1, -1}) {
        turn = {};
        for (int angle : {170, 179, 181, 202, 179, 165}) {
            auto r = glm::radians(double(sign * angle));
            turn.Follow({1, 0, 0}, {std::cos(r), std::sin(r), 0});
            Check(turn.major_ == (angle > 180), "drag across a semicircle and back");
        }
    }
}

SurfaceVersion CheckCircularStrokes(const SurfaceModel& base, const std::filesystem::path& path) {
    using P = glm::dvec3;
    const auto pi = std::numbers::pi;
    SurfaceOperation op{Tool::CENTER_CIRCLE};
    op.plane_ = PrincipalPlane(PlaneSource::XY, base.origin_);
    op.path_ = {{0, 0}, {5, 0}};
    auto round = EditSurface(base, op);
    Check(round && round->surface_->curves_.size() == 1 &&
              round->surface_->pieces_.size() == base.pieces_.size(),
          "center circle creates a free curve, no material change");
    auto& m = *round->surface_;
    const auto& c = m.exact_->curves_.front();
    auto controls = InspectCurve(m, 0);
    Check(controls && controls->degree_ == 2 && controls->closed_ && controls->spans_ == 4 &&
              controls->poles_.size() == 8 && controls->length_ && controls->radius_ &&
              std::abs(*controls->length_ - 10 * pi) < 1.e-7 &&
              std::abs(*controls->radius_ - 5) < 1.e-8, "rational circle dimensions");
    for (int j = 0; j <= 100; ++j) {
        auto p = c.Point(j * .01);
        Check(p && std::abs(glm::length(*p - base.origin_) - 5.) < 1.e-10,
              "constant radius between knots");
    }
    Check(m.sections_[0].circle_center_ && m.sections_[0].anchors_.size() == 4 &&
              m.Regions().size() == 1 && m.Regions()[0].Contains({0, 0}),
          "circle anchors and closed region");
    SurfaceOperation pull{Tool::EXTRUDE, Domain::AUTO, 0, {0}};
    pull.source_ = ExtrudeSource::PROFILE;
    pull.amount_ = 12.;
    auto cylinder = EditSurface(m, pull);
    Check(cylinder && std::abs(cylinder->surface_->pieces_.back().volume_ - 300. * pi) < 1.e-4,
          "circle region pulls a round solid");
    for (double offset : {1., -1.}) {
        auto wall = pull;
        wall.extrude_wall_ = offset;
        auto tube = EditSurface(m, wall);
        Check(tube && std::abs(tube->surface_->pieces_.back().volume_ -
                  12. * pi * (10. + offset)) < 1.e-5, "circular extrusion thickness");
    }
    auto cone = pull;
    cone.extrude_draft_ = 10.;
    auto frustum = EditSurface(m, cone);
    const double topRadius = 5. - 12. * std::tan(glm::radians(10.));
    Check(frustum && std::abs(frustum->surface_->pieces_.back().volume_ -
              4. * pi * (25. + 5. * topRadius + topRadius * topRadius)) < 1.e-4,
          "drafted circular region");
    for (double end : {0., -4., 4.}) {
        for (double thickness : {0., 1., -1.}) {
            auto tube = cone;
            tube.secondary_ = -end;
            tube.extrude_wall_ = thickness;
            auto built = EditSurface(m, tube);
            const double bottom = 5. - end * std::tan(glm::radians(10.));
            const double delta = thickness / std::cos(glm::radians(10.));
            const double expected = pi * (12. - end) * (thickness == 0.
                ? (bottom * bottom + bottom * topRadius + topRadius * topRadius) / 3.
                : std::abs(delta) * (bottom + topRadius + delta));
            Check(built && std::abs(built->surface_->pieces_.back().volume_ - expected) < 1.e-5,
                  "two-sided circular draft with normal wall offset");
            auto reverse = tube;
            reverse.extrude_axis_ = -m.Regions()[0].plane_.normal_;
            reverse.amount_ = -tube.amount_;
            reverse.secondary_ = -tube.secondary_;
            reverse.extrude_draft_ = -tube.extrude_draft_;
            auto mirrored = EditSurface(m, reverse);
            Check(mirrored && std::abs(mirrored->surface_->pieces_.back().volume_ - expected) < 1.e-5 &&
                      glm::distance(mirrored->surface_->pieces_.back().center_,
                                    built->surface_->pieces_.back().center_) < 1.e-6,
                  "reversing axis and signs preserves tapered tube");
            if (end == -4. && thickness == -1.) {
                auto replay = ReadSurface(*m.source_, built->surface_->history_);
                Check(replay && std::abs(replay->surface_->pieces_.back().volume_ - expected) < 1.e-5,
                      "replay drafted tube");
                Check(WriteSurface(*built->surface_, path / "complete.step"), "mixed STEP export");
                auto whole = LoadModel(path / "complete.step").exact_;
                Check(whole && whole->surface_->pieces_.size() == 2 &&
                          whole->surface_->curves_.size() == 1 &&
                          std::abs(whole->surface_->pieces_.front().volume_ - 64000.) < 1.e-5 &&
                          std::abs(whole->surface_->pieces_.back().volume_ - expected) < 1.e-5,
                      "SOLID-008 mixed STEP preserves solids and profile");
                auto circle = InspectCurve(*whole->surface_, 0);
                Check(circle && circle->radius_ && std::abs(*circle->radius_ - 5.) < 1.e-6 &&
                          whole->surface_->Regions().size() == 1, "reopened circle remains editable");
                auto rebuilt = EditSurface(*whole->surface_, pull);
                Check(rebuilt && rebuilt->surface_->pieces_.size() == 3 &&
                          std::abs(rebuilt->surface_->pieces_.back().volume_ - 300. * pi) < 1.e-5,
                      "extrude imported sketch again");
                Check(SurfaceContents(*built->surface_).Mixed(), "detect sketch plus solids");
                Check(WriteSurface(*built->surface_, path / "sleeve.step", SurfaceExport::PARTS),
                      "write conical tube");
                Check(WriteSurface(*built->surface_, path / "profile.step", SurfaceExport::FREE),
                      "write free profile");
                auto profile = LoadModel(path / "profile.step");
                Check(profile.exact_ && profile.geometry_->IsLine() && !profile.triangles_ &&
                          profile.exact_->surface_->pieces_.empty() &&
                          profile.exact_->surface_->Regions().size() == 1 &&
                          std::abs(profile.extents_[0] - 10.) < 1.e-5, "standalone STEP profile");
                auto solid = EditSurface(*profile.exact_->surface_, pull);
                Check(solid && !solid->display_->IsLine() && solid->surface_->pieces_.size() == 1 &&
                          std::abs(solid->surface_->pieces_[0].volume_ - 300. * pi) < 1.e-5,
                      "extrude first body from standalone STEP");
                auto restored = ReadSurface(*solid->surface_->source_, solid->surface_->history_);
                Check(restored && restored->surface_->pieces_.size() == 1 &&
                          std::abs(restored->surface_->pieces_[0].volume_ - 300. * pi) < 1.e-5,
                      "replay first solid from curve file");
                auto sketch = CAD::LoadGeometryFile(path / "profile.step");
                Check(sketch && sketch.bodies_.empty() && sketch.curves_.size() == 1 &&
                          glm::distance(*sketch.curves_.front().Point(0.), *c.Point(0.)) < 1.e-6,
                      "retain source profile and local coordinates");
                auto imported = LoadModel(path / "sleeve.step").exact_;
                Check(imported && imported->surface_->pieces_.size() == 2 &&
                          std::abs(imported->surface_->pieces_.back().volume_ - expected) < 1.e-5,
                      "STEP conical tube volume");
            }
        }
    }
    auto collapsed = cone;
    collapsed.extrude_wall_ = -4.;
    Check(!EditSurface(m, collapsed), "reject inside wall beyond cone apex");
    SurfaceDrag scrub{};
    scrub.parameter_ = SurfaceDrag::Parameter::WALL;
    auto [safeTube, last] = scrub.Recover(collapsed, [&](const auto& trial) {
        return EditSurface(m, trial);
    });
    const double bound = -topRadius * std::cos(glm::radians(10.));
    Check(safeTube && last && *last > bound && *last <= bound + .001 &&
              safeTube->surface_->history_.back().extrude_wall_ == *last,
          "stop at conical tube collapse");
    const auto& caps = cylinder->surface_->pieces_.back().planes_;
    int count = 0;
    for (uint32_t i = 0; i < caps.size(); ++i) {
        if (!caps[i]) continue;
        SurfaceOperation cap{Tool::EXTRUDE, Domain::FACE, 1, {i}, 2, 12., 4.};
        cap.extrude_wall_ = 1.;
        cap.extrude_draft_ = 10.;
        auto sleeve = EditSurface(*cylinder->surface_, cap);
        const double delta = 1. / std::cos(glm::radians(10.));
        const double expected = 16. * pi * delta * (10. - 8. * std::tan(glm::radians(10.)) + delta);
        Check(sleeve && std::abs(sleeve->surface_->pieces_.back().volume_ - expected) < 1.e-5,
              "drafted tube from cylinder cap");
        ++count;
    }
    Check(count == 2, "tested both cylinder caps");
    cone.extrude_axis_ = glm::dvec3(.6, 0., .8);
    Check(!EditSurface(m, cone), "reject oblique draft");
    auto slantedCircle = pull;
    slantedCircle.extrude_axis_ = glm::dvec3(.6, 0., .8);
    auto oblique = EditSurface(m, slantedCircle);
    Check(oblique && std::abs(oblique->surface_->pieces_.back().volume_ - 240. * pi) < 1.e-4,
          "oblique circle region");
    auto buried = ExtrudeRegions(m, pull, {ExtrudeMode::CUT, {0}});
    Check(!buried || std::abs(buried->surface_->pieces_[0].volume_ - (64000. - 300. * pi)) < 1.e-4,
          "never discard an enclosed void or return its tool as material");
    for (bool through : {false, true}) {
        pull.amount_ = 30.;
        pull.secondary_ = through ? 30. : 0.;
        auto bore = ExtrudeRegions(m, pull, {ExtrudeMode::CUT, {0}});
        const double expected = 64000. - (through ? 1000. : 500.) * pi;
        Check(bore && bore->surface_->pieces_.size() == 1 &&
                  std::abs(bore->surface_->pieces_[0].volume_ - expected) < 1.e-4,
              "analytic cylinder cuts blind and through holes");
    }
    pull.amount_ = 12.;
    pull.secondary_ = 0.;
    pull.source_ = ExtrudeSource::CURVE;
    auto skin = EditSurface(m, pull);
    Check(skin && skin->surface_->pieces_.back().kind_ == SurfaceKind::PATCH,
          "circle boundary pulls a cylindrical sheet");
    Check(WriteSurface(*skin->surface_, path / "mixed-sheet.step"), "write body, sheet and circle");
    auto mixed = LoadModel(path / "mixed-sheet.step").exact_;
    Check(mixed && mixed->surface_->pieces_.size() == 2 &&
              mixed->surface_->pieces_.front().kind_ == SurfaceKind::SOLID &&
              mixed->surface_->pieces_.back().kind_ == SurfaceKind::PATCH &&
              mixed->surface_->curves_.size() == 1 && mixed->surface_->Regions().size() == 1,
          "SOLID-008 mixed STEP keeps free cylindrical sheet and source circle");
    Check(WriteSurface(*skin->surface_, path / "free.step", SurfaceExport::FREE),
          "write free geometry without body");
    auto freeGeometry = LoadModel(path / "free.step").exact_;
    Check(freeGeometry && freeGeometry->surface_->pieces_.size() == 1 &&
              freeGeometry->surface_->pieces_[0].kind_ == SurfaceKind::PATCH &&
              freeGeometry->surface_->curves_.size() == 1,
          "free surface and curve group stays separate");
    SurfaceOperation pole{Tool::MOVE_POLE, Domain::POINT, 0, {0,0}};
    pole.pole_ = P(6, 0, 0);
    auto changed = EditSurface(m, pole);
    Check(changed && InspectCurve(*changed->surface_, 0)->closed_ &&
              !InspectCurve(*changed->surface_, 0)->radius_ &&
              changed->surface_->Regions().size() == 1, "editing seam keeps loop welded");

    op.tool_ = Tool::DIAMETER_CIRCLE;
    op.path_ = {{-5,0}, {5,0}};
    op.tilt_circle_ = true;
    auto tilted = EditSurface(base, op);
    Check(tilted && tilted->surface_->Regions().size() == 1 &&
              std::abs(tilted->surface_->Regions()[0].plane_.normal_.y) > .99999,
          "V rotates circle around its diameter");
    op.tilt_circle_ = false;
    op.tool_ = Tool::THREE_CIRCLE;
    op.path_.push_back({0, 0});
    Check(!EditSurface(base, op), "reject collinear picks");
    op.depths_ = {0, 0, 5};
    auto spatial = EditSurface(base, op);
    Check(spatial && spatial->surface_->Regions().size() == 1 &&
              std::abs(*InspectCurve(*spatial->surface_,0)->length_ - 10*pi) < 1.e-6,
          "circle in the plane of three spatial snaps");
    op.tool_ = Tool::THREE_ARC;
    auto arc = EditSurface(base, op);
    Check(arc && arc->surface_->Regions().empty() &&
              glm::distance(*arc->surface_->exact_->curves_.front().Point(.5),
                            base.origin_ + P(0, 0, 5)) < 1.e-8, "third click is on arc, not end");
    op.depths_.clear();
    op.path_ = {{5, 0}, {0, 5}, {-5, 0}};
    auto major = EditSurface(base, op);
    Check(major && std::abs(*InspectCurve(*major->surface_, 0)->length_ - 7.5*pi) < 1.e-6,
          "three-point major arc");
    op.tool_ = Tool::CENTER_ARC;
    op.path_ = {{0, 0}, {5, 0}, {0, 50}};
    op.flip_arc_ = true;
    auto flipped = EditSurface(base, op);
    Check(flipped && std::abs(*InspectCurve(*flipped->surface_, 0)->length_ - 7.5*pi) < 1.e-6,
          "flipped center arc length");
    for (int i = 0; i <= 32; ++i) {
        auto a = flipped->surface_->exact_->curves_.front().Point(i / 32.);
        auto b = major->surface_->exact_->curves_.front().Point(i / 32.);
        Check(a && b && glm::distance(*a, *b) < 1.e-8,
              "flipped center arc projects pointer to rim");
    }
    auto grownArc = EditSurface(*flipped->surface_, {Tool::OFFSET_CURVE, Domain::EDGE, 0, {0}, 2, 2.});
    Check(grownArc && grownArc->surface_->Regions().empty(), "offset major arc stays open");
    auto grownInfo = InspectCurve(*grownArc->surface_, 1);
    Check(grownInfo && grownInfo->radius_ && grownInfo->sweep_ &&
              std::abs(*grownInfo->radius_ - 7.) < 1.e-7 &&
              std::abs(*grownInfo->sweep_ - 270.) < 1.e-7, "preserve major arc sweep and radius");
    op.flip_arc_ = false;
    auto quarter = EditSurface(base, op);
    Check(quarter && quarter->surface_->Regions().empty() &&
              std::abs(*InspectCurve(*quarter->surface_,0)->sweep_ - 90.) < 1.e-7,
          "quarter arc readout");
    SurfaceOperation radial{Tool::LINE};
    radial.plane_ = op.plane_;
    radial.path_ = {{0,5}, {0,0}, {5,0}};
    auto section = EditSurface(*quarter->surface_, radial);
    Check(section && section->surface_->Regions().size() == 1, "arc and two lines close");
    pull.source_ = ExtrudeSource::PROFILE;
    auto wedge = EditSurface(*section->surface_, pull);
    Check(wedge && std::abs(wedge->surface_->pieces_.back().volume_ - 75*pi) < 1.e-4,
          "extrude a circular sector");
    auto tangent = TangentSupport(*quarter->surface_, 0, 1.);
    Check(tangent && glm::distance(tangent->u_, P(-1,0,0)) < 1.e-9 &&
              !TangentSupport(*quarter->surface_,1,0.), "exact tangent from the native derivative");
    op.tool_ = Tool::TANGENT_ARC;
    op.plane_ = tangent;
    op.path_ = {{0,0},{5,-5}};
    auto next = EditSurface(*quarter->surface_, op);
    Check(next && next->surface_->curves_.size() == 2, "tangent continuation");
    auto jet = next->surface_->exact_->curves_.back().Jet(0.,1);
    Check(jet && glm::distance((*jet)[0], tangent->origin_) < 1.e-8 &&
              glm::distance(glm::normalize((*jet)[1]), tangent->u_) < 1.e-8,
          "coincident tangent with matching direction");
    op.path_.back() = {5,0};
    Check(!EditSurface(base,op), "reject a chord parallel to the tangent");
    return wedge;
}

SurfaceVersion CheckRegionBatch(const SurfaceModel& base) {
    SurfaceOperation line{Tool::LINE};
    line.plane_ = PrincipalPlane(PlaneSource::XY, base.origin_);
    line.path_  = {
        {-15, -5},
        { -5, -5},
        { -5,  5},
        {-15,  5},
        {-15, -5}
    };
    auto first = EditSurface(base, line);
    Check(bool(first), "left slot");
    for (auto& p : line.path_) {
        p.x += 20;
    }
    auto drawing = EditSurface(*first->surface_, line);
    Check(drawing && drawing->surface_->Regions().size() == 2, "two profiles");
    const auto&  model = *drawing->surface_;
    SurfaceDraft pick;
    pick.pending_ = Tool::EXTRUDE;
    Check(
        pick.PickRegion(model, 0, {}, false) && pick.engaged_ && pick.SelectingRegions(),
        "E before region");
    Check(
        pick.PickRegion(model, 1, {}, true) && pick.op_.ids_ == std::vector<uint32_t>({0, 1}),
        "shift adds a second profile");
    Check(
        pick.PickRegion(model, 0, {}, true) && pick.op_.ids_ == std::vector<uint32_t>{1},
        "toggle first profile off");
    Check(pick.PickRegion(model, 1, {}, true) && !pick.Selected(), "toggle last profile off");
    Check(
        pick.PickRegion(model, 0, {}, false) && pick.PickRegion(model, 1, {}, true) &&
            !pick.engaged_,
        "preselect two profiles");
    SurfaceOperation op = pick.op_;
    op.amount_          = 30.;
    auto batch          = EditSurface(model, op);
    Check(
        batch && batch->surface_->pieces_.size() == 3 &&
            batch->surface_->history_.size() == model.history_.size() + 2 &&
            batch->surface_->curves_ == model.curves_,
        "new body mode appends two solids in one batch");
    auto total = [](const SurfaceVersion& v) {
        double result = 0;
        for (auto& p : v->surface_->pieces_) {
            result += p.volume_;
        }
        return result;
    };
    Check(std::abs(total(batch) - 70000.) < 1.e-5, "volume of two independent extrusions");
    auto oblique = op;
    const auto& plane = model.Regions().front().plane_;
    oblique.extrude_axis_ = .6 * plane.u_ + .8 * plane.normal_;
    auto slanted = EditSurface(model, oblique);
    Check(slanted && std::abs(total(slanted) - 68800.) < 1.e-5 &&
              slanted->surface_->history_.back().extrude_axis_ == oblique.extrude_axis_,
          "free direction on multiple profiles");
    auto combine = [&](ExtrudeMode mode, bool keep, double volume, const char* name) {
        auto v = ExtrudeRegions(model, op, RegionExtrusion{mode, {0}, keep});
        Check(
            v && std::abs(total(v) - volume) < 1.e-5 && v->surface_->curves_ == model.curves_ &&
                v->surface_->history_.size() == model.history_.size() + 3 &&
                v->surface_->history_.back().Boolean(),
            name);
        return v;
    };
    combine(ExtrudeMode::UNION, false, 66000., "two pads add only the material above the block");
    combine(ExtrudeMode::INTERSECTION, false, 4000., "two closed intersections");
    combine(ExtrudeMode::SLICE, false, 66000., "slice keeps all fragments");
    auto keep = combine(ExtrudeMode::CUT, true, 66000., "kept cutters and removed common volume");
    Check(keep->surface_->pieces_.size() == 3, "keep two cutters");
    auto cut = combine(ExtrudeMode::CUT, false, 60000., "dual pocket volume");
    Check(cut->surface_->pieces_.size() == 1, "cut leaves one solid");
    op.secondary_ = 30.;
    combine(ExtrudeMode::CUT, false, 56000., "symmetric through slots");
    Check(
        !ExtrudeRegions(model, op, {ExtrudeMode::CUT, {1}}) &&
            !ExtrudeRegions(model, op, {ExtrudeMode::UNION, {}}),
        "targets must be preexisting bodies");
    op.ids_ = {0, 0};
    Check(!EditSurface(model, op), "repeated profile rejected");
    op.ids_ = {0, 2};
    Check(
        !EditSurface(model, op) && model.pieces_.size() == 1 && model.history_.size() == 2,
        "no partial batch on invalid id");
    line.plane_->origin_.z += 5;
    auto parallel = EditSurface(model, line);
    Check(
        parallel && parallel->surface_->Regions().size() == 3 &&
            !EditSurface(*parallel->surface_, op),
        "do not conflate parallel planes");
    return cut;
}

SurfaceVersion CheckDrawingRegions(const SurfaceModel& model) {
    SurfaceOperation line{Tool::LINE};
    line.plane_          = PrincipalPlane(PlaneSource::YZ, model.origin_);
    auto           plane = FreePlane(*line.plane_);
    SurfaceVersion drawing;
    auto           add = [&](std::vector<glm::dvec2> path) {
        line.path_ = std::move(path);
        drawing    = EditSurface(drawing ? *drawing->surface_ : model, line);
        Check(bool(drawing), "append drawing stroke");
    };
    auto pick = [&](glm::dvec2 uv) {
        uint32_t id      = ~0u;
        auto     regions = drawing->surface_->Regions();
        for (uint32_t i = 0; i < regions.size(); ++i) {
            auto& r = regions[i];
            if (r.Contains(r.plane_.Local(plane.Point(uv)))) {
                Check(id == ~0u, "non-overlapping region picks");
                id = i;
            }
        }
        Check(id != ~0u, "pick bounded sketch region");
        return id;
    };
    auto pull = [&](glm::dvec2 uv, double expected) {
        SurfaceOperation op{Tool::EXTRUDE, Domain::AUTO, 0, {pick(uv)}};
        op.source_    = ExtrudeSource::PROFILE;
        op.amount_    = -3.;
        op.secondary_ = -1.;
        auto version  = EditSurface(*drawing->surface_, op);
        Check(
            version && version->surface_->pieces_.size() == 2 &&
                version->surface_->curves_ == drawing->surface_->curves_,
            "exact drawing extrusion");
        Check(
            std::abs(version->surface_->pieces_.back().volume_ - expected) < 1.e-5,
            "drawing volume");
        return version;
    };
    add({
        { 0, 0},
        {20, 0}
    });
    add({
        {20, 20},
        {20,  0}
    });
    add({
        { 0, 20},
        {20, 20}
    });
    Check(drawing->surface_->Regions().empty(), "three open sides");
    add({
        {0,  0},
        {0, 20}
    });
    auto square    = drawing;
    auto projected = StrokeProjection(*square->surface_, 0, .2, plane, {4, .1});
    Check(
        projected && glm::distance(*projected, glm::dvec2{4, 0}) < 1.e-9,
        "snap along straight stroke");
    Check(square->surface_->Regions().size() == 1, "independent lines in reverse order");
    pull({4, 4}, 1600.);
    add({
        { 5,  5},
        {15,  5},
        {15, 15},
        { 5, 15},
        { 5,  5}
    });
    Check(
        drawing->surface_->Regions().size() == 2 && pick({3, 3}) != pick({9, 9}),
        "outer and inner picks");
    auto ring = pull({3, 3}, 1200.);
    Check(ring->surface_->pieces_.back().faces_ == 10, "four through hole walls");
    pull({9, 9}, 400.);
    add({
        { 7,  7},
        { 7, 13},
        {13, 13},
        {13,  7},
        { 7,  7}
    });
    pull({3, 3}, 1200.);
    pull({6, 6}, 256.);
    pull({8, 8}, 144.);
    drawing = square;
    add({
        {10, -1},
        {10, 22}
    });
    auto junctions = DrawingJunctions(*drawing->surface_);
    Check(junctions.size() == 2, "two snap intersections");
    add({
        {10, 10},
        {20, 10}
    });
    add({
        {10, 15},
        { 7, 16}
    });
    add({
        { 5, 0},
        {17, 0}
    });
    Check(drawing->surface_->Regions().size() == 3, "crossings, T junction, spur and overlap");
    pull({3, 3}, 800.);
    pull({13, 3}, 400.);
    pull({13, 13}, 400.);
    drawing = square;
    line.plane_->origin_ += plane.normal_;
    add({
        {10, -1},
        {10, 22}
    });
    Check(drawing->surface_->Regions().size() == 1, "parallel workplanes stay separate");
    line.plane_->origin_ -= plane.normal_;
    drawing      = square;
    line.tool_   = Tool::SPLINE;
    line.spline_ = SplineMode::CLOSED_THROUGH;
    add({
        { 6,  6},
        {14,  6},
        {14, 14},
        { 6, 14}
    });
    Check(drawing->surface_->Regions().size() == 2, "periodic hole");
    auto curved  = drawing;
    auto p       = curved->surface_->exact_->curves_[4].Point(.13);
    auto snapped = StrokeProjection(*curved->surface_, 4, .12, plane, plane.Local(p.value()));
    Check(
        snapped && glm::distance(plane.Point(*snapped), *p) < 1.e-6,
        "snap to native periodic spline");
    drawing.reset();
    add(line.path_);
    SurfaceOperation legacy{Tool::EXTRUDE, Domain::AUTO, 0, {0}};
    legacy.source_ = ExtrudeSource::REGION;
    legacy.amount_ = -4;
    auto reference = EditSurface(*drawing->surface_, legacy);
    Check(bool(reference), "standalone spline reference");
    auto volume = reference->surface_->pieces_.back().volume_;
    drawing     = curved;
    pull({10, 10}, volume);
    auto bored = pull({2, 2}, 1600. - volume);
    Check(bored->surface_->pieces_.back().faces_ == 10, "exact curved hole");
    drawing.reset();
    line.spline_ = SplineMode::CONTROL;
    add({
        { 0,  0},
        { 0, 10},
        {10, 10},
        {10,  0}
    });
    line.tool_   = Tool::LINE;
    line.spline_ = SplineMode::LEGACY;
    add({
        { 0, 0},
        {10, 0}
    });
    Check(drawing->surface_->Regions().size() == 1, "mixed line and cubic lens");
    pull({5, 1}, 240.);
    return ring;
}

SurfaceVersion CheckClosedStrokes(const SurfaceModel& model) {
    SurfaceOperation op{Tool::LINE};
    op.plane_              = PrincipalPlane(PlaneSource::YZ, model.origin_);
    auto             plane = FreePlane(*op.plane_);
    StrokeInput      input;
    const glm::dvec3 anchor{1., 2., 0.};
    auto             readout = LineDimensions(input, plane, anchor, glm::dvec3(4., 6., 0.));
    Check(readout[0] == "5.000 mm" && readout[1] == "53.13 °", "line card tracks cursor");
    auto normal = LineDimensions(input, plane, anchor, glm::dvec3(1., 2., -40.));
    Check(normal[0] == "40.000 mm" && normal[1] == "— °", "normal segment has no in-plane angle");
    input.Type('2');
    input.Type('5');
    readout = LineDimensions(input, plane, anchor, glm::dvec3(4., 6., 0.));
    Check(readout[0].empty() && readout[1] == "53.13 °", "typed length stays untouched");
    input.Focus(1);
    input.Type('-');
    readout = LineDimensions(input, plane, anchor, glm::dvec3(4., 6., 0.));
    Check(readout[0].empty() && readout[1].empty(), "unfinished angle stays editable");
    input.Type('9');
    input.Type('0');
    Check(
        input.Valid() &&
            glm::distance(input.Target(plane, {1, 2, 0}, {4, 5, 0}), glm::dvec3(1, -23, 0)) < 1.e-8,
        "polar segment");
    Check(
        !input.Axis(0, plane, true) && input.Axis(1, plane) &&
            glm::distance(input.Target(plane, {1, 2, 0}, {4, 5, 0}), glm::dvec3(26, 2, 0)) < 1.e-8,
        "in-plane axis");
    Check(
        input.Axis(0, plane) &&
            glm::distance(input.Target(plane, {1, 2, 0}, {1, 2, 0}), glm::dvec3(1, 2, 25)) <
                1.e-8 &&
            glm::distance(input.Target(plane, {1, 2, 0}, {4, 5, -8}), glm::dvec3(1, 2, -25)) <
                1.e-8,
        "normal axis positive and negative direction");
    input.Focus(0);
    input.Type('0');
    Check(!input.Valid(), "no zero segment");
    op.path_ = {
        { 0, 0},
        {12, 0},
        {13, 2},
        { 0, 0}
    };
    auto line = EditSurface(model, op);
    Check(line && line->surface_->curves_.back().size() == 4, "exact polyline corners");
    SurfaceOperation pull{Tool::EXTRUDE, Domain::AUTO, 0, {0}};
    pull.source_    = ExtrudeSource::REGION;
    pull.amount_    = 4;
    pull.secondary_ = 2;
    auto solid      = EditSurface(*line->surface_, pull);
    Check(
        solid && solid->surface_->pieces_.size() == 2 &&
            std::abs(solid->surface_->pieces_.back().volume_ - 72.) < 1.e-6 &&
            solid->surface_->curves_ == line->surface_->curves_,
        "region two distances");
    SurfaceDraft draw;
    draw.work_ = {PlaneSource::YZ, *op.plane_, 3.};
    draw.BeginDrawing(Tool::LINE, *line);
    auto targets = draw.Support(*line->surface_).snaps_.size();
    draw.BeginDrawing(Tool::SPLINE, *line);
    Check(
        draw.Support(*line->surface_).snaps_.size() == targets, "line and spline use same anchors");
    draw.BeginDrawing(Tool::CIRCLE, *line);
    Check(
        targets == 1 && draw.Support(*line->surface_).snaps_.size() > targets + 2,
        "only primitive sketches project curve ends");
    draw.Clear();
    draw.pending_ = Tool::EXTRUDE;
    Check(
        draw.Allows(Domain::EDGE) && draw.Allows(Domain::FACE) && !draw.Allows(Domain::BODY),
        "extrude pick filter");
    draw.Clear();
    draw.op_         = pull;
    draw.op_.amount_ = draw.op_.secondary_ = 0.;
    Check(
        draw.Selected() && !draw.Active() && draw.ShortcutNumbers() &&
            SurfaceTools(*line->surface_, draw.op_) == std::vector{Tool::EXTRUDE},
        "region selection context");
    draw.engaged_ = true;
    Check(draw.Active() && !draw.Drawing() && !draw.ShortcutNumbers(), "armed region extrusion");
    auto& region  = line->surface_->sections_.front();
    auto  project = [](glm::dvec2 p) { return p * 10.; };
    auto  visible = [](glm::dvec3) { return true; };
    auto  behind  = [](glm::dvec3) { return false; };
    auto  offset  = plane;
    offset.origin_ += plane.normal_;
    auto& sections = line->surface_->sections_;
    auto  midpoint = SnapStroke(sections, plane, {61, 1}, project, visible);
    Check(
        midpoint && glm::distance(*midpoint, glm::dvec2(6, 0)) < 1.e-10 &&
            !SnapStroke(sections, offset, {61, 1}, project, visible) &&
            !SnapStroke(sections, plane, {61, 1}, project, behind) &&
            !SnapStroke(sections, plane, {70, 1}, project, visible),
        "visible coplanar midpoint snap");
    Check(region.Contains({0, 0}) && !region.Contains({100, 100}), "region pick");
    pull.source_ = ExtrudeSource::CURVE;
    auto patch   = EditSurface(*line->surface_, pull);
    Check(patch && patch->surface_->pieces_.back().kind_ == SurfaceKind::PATCH, "boundary sheet");
    auto obliqueSheet = pull;
    obliqueSheet.extrude_axis_ = .6 * plane.u_ + .8 * plane.normal_;
    auto sheet = EditSurface(*line->surface_, obliqueSheet);
    Check(sheet && sheet->surface_->pieces_.back().kind_ == SurfaceKind::PATCH &&
              sheet->surface_->history_.back() == obliqueSheet, "free direction boundary sheet");
    pull.source_    = ExtrudeSource::REGION;
    pull.secondary_ = -4;
    Check(!EditSurface(*line->surface_, pull), "zero total travel");
    pull.secondary_ = -2;
    pull.amount_    = -2;
    auto reverse    = EditSurface(*line->surface_, pull);
    Check(
        reverse && std::abs(reverse->surface_->pieces_.back().volume_ - 48.) < 1.e-6,
        "negative symmetric region");
    auto invalid  = op;
    invalid.path_ = {
        { 0,  0},
        {10, 10},
        { 0, 10},
        {10,  0},
        { 0,  0}
    };
    auto crossing = EditSurface(model, invalid);
    Check(
        crossing && crossing->surface_->sections_[0].triangles_.empty() &&
            !EditSurface(*crossing->surface_, pull),
        "self crossing region");
    invalid.path_.resize(3);
    auto open = EditSurface(model, invalid);
    Check(open && !EditSurface(*open->surface_, pull), "no open regions");
    invalid.path_.resize(2);
    auto straight = EditSurface(model, invalid);
    Check(
        straight &&
            glm::distance(straight->surface_->sections_[0].plane_.normal_, plane.normal_) < 1.e-10,
        "single line remembers YZ support for extrusion");
    auto control = InspectCurve(*line->surface_, 0);
    Check(control && control->closed_ && control->poles_.size() == 3, "shared line seam");
    SurfaceOperation move{
        Tool::MOVE_POLE, Domain::POINT, 0, {0, 0}
    };
    move.pole_  = control->poles_.front() + glm::dvec3(0, 1, 1);
    auto edited = EditSurface(*line->surface_, move);
    Check(
        edited && edited->surface_->curves_[0].front() == edited->surface_->curves_[0].back(),
        "move line seam");
    op.tool_ = Tool::SPLINE;
    op.path_.pop_back();
    for (int n = 3; n <= 5; ++n) {
        for (auto mode : {SplineMode::CLOSED_THROUGH, SplineMode::CLOSED_CONTROL}) {
            op.spline_   = mode;
            auto preview = PreviewSpline(plane, op.path_, mode);
            auto loop    = EditSurface(model, op);
            Check(
                loop && preview.poles_.size() == n + 1 && !preview.line_.empty() &&
                    glm::distance(preview.line_.front(), preview.line_.back()) < 1.e-9,
                "periodic fit");
            auto poles = InspectCurve(*loop->surface_, 0);
            Check(
                poles && poles->closed_ && poles->poles_.size() == n && poles->spans_ == n,
                "no duplicate controls");
            auto& curve = loop->surface_->exact_->curves_[0];
            for (int i = 0; i < n; ++i) {
                auto p = mode == SplineMode::CLOSED_CONTROL ? poles->poles_[i] + model.origin_
                                                            : curve.Point(double(i) / n).value();
                Check(glm::distance(p, plane.Point(op.path_[i])) < 1.e-8, "periodic mode");
            }
            for (unsigned index : {0u, 1u, unsigned(n - 1)}) {
                move.ids_[1] = index;
                move.pole_   = poles->poles_[index] + glm::dvec3(0, 1, 1);
                edited       = EditSurface(*loop->surface_, move);
                Check(
                    edited && PreviewPole(*loop->surface_, move) == edited->surface_->curves_[0],
                    "periodic pole preview");
                auto& c = edited->surface_->exact_->curves_[0];
                auto  a = c.Jet(0., 2, false).value(), b = c.Jet(1., 2, true).value();
                for (int j = 0; j <= 2; ++j) {
                    Check(glm::distance(a[j], b[j]) < 1.e-8, "periodic C2 seam");
                }
            }
        }
        op.path_.emplace_back(n == 3 ? 10. : 0., 10.);
    }
    op.path_ = {
        { 0,  0},
        {10,  0},
        {10, 10},
        { 0, 10}
    };
    for (auto mode : {SplineMode::CLOSED_THROUGH, SplineMode::CLOSED_CONTROL}) {
        op.spline_ = mode;
        auto round = EditSurface(model, op);
        Check(round && round->surface_->sections_[0].Contains({0, 0}), "periodic fill");
        auto body = EditSurface(*round->surface_, pull);
        Check(
            body && body->surface_->pieces_.back().faces_ == 6 &&
                body->surface_->pieces_.back().volume_ > 0,
            "periodic solid");
        pull.source_ = ExtrudeSource::CURVE;
        auto sheet   = EditSurface(*round->surface_, pull);
        Check(
            sheet && sheet->surface_->pieces_.back().kind_ == SurfaceKind::PATCH, "periodic sheet");
        const auto& surface = std::get<CAD::Surface>(sheet->surface_->exact_->shapes_.back());
        for (int i = 0; i <= 64; ++i) {
            const auto u      = double(i) / 64.;
            auto       source = round->surface_->exact_->curves_[0].Point(u);
            auto       base   = surface.Point(u, 0.);
            auto       top    = surface.Point(u, 1.);
            Check(
                source && base && top &&
                    glm::length(*base - *source - 2. * plane.normal_) < 1.e-8 &&
                    glm::length(*top - *source + 2. * plane.normal_) < 1.e-8,
                "sheet preserves exact periodic parameterization");
        }
        move.ids_[1] = 0;
        move.pole_   = InspectCurve(*round->surface_, 0)->poles_.front() + plane.normal_;
        auto warped  = EditSurface(*round->surface_, move);
        pull.source_ = ExtrudeSource::REGION;
        Check(warped && !EditSurface(*warped->surface_, pull), "reject nonplanar region");
        edited = body;
    }
    return edited;
}

void CheckReferenceStroke(const MeshVersion& base) {
    // Orthographic isometric view. The six click centers and two visible
    // interior poles were read from the same 2800 x 2048 reference frame.
    const auto&      model    = *base.surface_;
    const glm::dvec2 pixels[] = {
        {883.5, 963.5},
        { 1025,  1045},
        { 1426, 735.5},
        { 1799,  1030},
        { 1310, 280.5},
        {847.5, 888.5},
        { 2094,  1774}
    };
    const glm::dvec2 zero(1615, 1053);
    const auto       squash = 1. / std::sqrt(3.), up = std::sqrt(2. / 3.);
    auto project = [&](glm::dvec3 p) { return zero + glm::dvec2(p.x, p.y * squash - p.z * up); };
    SurfaceDraft draw;
    draw.work_ = {PlaneSource::XY, PrincipalPlane(PlaneSource::XY, model.origin_)};
    draw.BeginDrawing(Tool::SPLINE, base);
    auto& op    = draw.op_;
    auto  plane = draw.Support(model);
    for (size_t i = 0; i < std::size(pixels); ++i) {
        auto offset = pixels[i] - zero;
        // Fourth click is on the right vertical box edge, 23 pixels above its base.
        double     z = i == 3 ? 23. / up : 0.;
        glm::dvec3 local(offset.x, (offset.y + up * z) / squash, z);
        Check(draw.spline_.Set(op, i, local, i == 3), "add measured point");
        Check(draw.spline_.level_ == 0., "transient edge snap leaves construction plane in place");
        if (i == 3) {
            Check(
                draw.spline_.Step(op, false) && op.depths_.empty() && draw.spline_.Step(op, true) &&
                    draw.spline_.level_ == 0. && op.StrokePoint(i).z == z,
                "undo redo transient snap");
        }
        if (i < 1) {
            continue;
        }
        auto preview = PreviewSpatialSpline(plane, op.StrokePath(), op.spline_);
        auto version = EditSurface(model, op);
        Check(version && preview.poles_.size() == i + 1, "one pole per through-point");
        const auto& fixed = *version->surface_;
        auto        info  = InspectCurve(fixed, fixed.curves_.size() - 1);
        Check(
            info && info->degree_ == std::min<size_t>(i, 3) &&
                info->spans_ == i + 1 - info->degree_,
            "continuous cubic span growth");
        auto& line = fixed.curves_.back();
        Check(preview.line_.size() == line.size(), "spatial preview sample count");
        for (size_t j = 0; j < line.size(); ++j) {
            Check(
                glm::distance(glm::dvec3(line[j]), preview.line_[j]) < .0002,
                "spatial samples match after commit");
        }
        if (i == 5 || i == 6) {
            double top = 1.e10, right = -1.e10;
            for (auto p : preview.line_) {
                auto q = project(p);
                top    = std::min(q.y, top);
                right  = std::max(q.x, right);
            }
            if (i == 5) {
                Check(
                    glm::distance(project(preview.poles_[1]), glm::dvec2(1104, 1224)) < 3. &&
                        glm::distance(project(preview.poles_[2]), glm::dvec2(1402, 308)) < 3.,
                    "reference control polygon");
                Check(
                    std::abs(top - 77.) < 3. && std::abs(right - 1861.) < 3.,
                    "blue reference outline");
                Check(
                    draw.SetSplineMode(SplineMode::CONTROL) &&
                        draw.SetSplineMode(SplineMode::THROUGH) &&
                        DraftPoles(fixed, plane) ==
                            PreviewSpatialSpline(plane, op.StrokePath(), op.spline_).poles_,
                    "mode round trip preserves measured curve");
            } else {
                Check(std::abs(top - 256.) < 3., "green reference outline");
            }
        }
    }
}

void CheckDrawingSnaps(const SurfaceModel& model) {
    glm::dmat4 clip(1.);
    clip[0][0]  = .02;
    clip[1][1]  = .02;
    clip[2][0]  = .009;
    clip[2][1]  = .007;
    clip[2][2]  = .01;
    clip[0][3]  = .004;
    auto screen = [&](glm::dvec3 p) {
        const auto h = clip * glm::dvec4(p - model.origin_, 1.);
        return glm::dvec2(500.) + glm::dvec2(h) * glm::dvec2(500., -500.) / h.w;
    };
    {
        const glm::dvec3 origin(320., -150., 80.), start(2., 4., 13.), end(29., -23., 13.);
        const auto camera = PrincipalPlane(PlaneSource::XY, origin);
        const glm::dvec2 size(1000.);
        const auto cursor = screen(model.origin_ + end);
        auto point = ExtrudeCanvasPoint({}, camera, origin, start, clip, size, cursor, false, 1.);
        Check(point && glm::distance(*point, end) < 1.e-9, "perspective drag preserves start depth");
        Workplane locked{PlaneSource::XY, camera, 13.};
        point = ExtrudeCanvasPoint(locked, {}, origin, glm::dvec3(0.), clip, size, cursor, true, 5.);
        Check(point && *point == glm::dvec3(30., -25., 13.), "locked plane offset and local grid");
        Check(!ExtrudeCanvasPoint({}, camera, origin, {}, clip, size, {-1., 220.}, false, 1.) &&
                  !ExtrudeCanvasPoint({}, camera, origin, {}, clip, size, {500., 1000.}, false, 1.) &&
                  !ExtrudeCanvasPoint({}, camera, origin, {}, glm::dmat4(0.), size, cursor, false, 1.) &&
                  !ExtrudeCanvasPoint({}, {}, origin, {}, clip, size, cursor, true, 5.),
              "ignore missing, singular and outside viewport picks");
        ExtrudePointer pointer;
        pointer.point_ = start;
        pointer.Press({100, 100}, true);
        pointer.point_ = end;
        auto click = pointer.Release({102, 101});
        Check(!click.from_ && click.to_ == start && !pointer.press_, "click tolerance");
        pointer.point_ = start;
        pointer.Press({100, 100}, true);
        pointer.point_ = end;
        auto drag = pointer.Release({103, 100});
        Check(drag.from_ == start && drag.to_ == end && !pointer.down_, "drag origin and endpoint");
        pointer.point_ = start;
        pointer.Press({100, 100}, false);
        pointer.point_ = end;
        auto pivot = pointer.Release({200, 200});
        Check(!pivot.from_ && pivot.to_ == end, "pivot and second click never create a new start");
        pointer.point_ = start;
        pointer.Press({1, 100}, true);
        pointer.point_.reset();
        auto outside = pointer.Release({-1, 100});
        Check(!outside.from_ && !outside.to_ && !pointer.press_, "outside release cancels even near edge");
    }
    auto visible = [](glm::dvec3) { return true; };
    auto hidden  = [](glm::dvec3) { return false; };
    auto p       = model.origin_ + glm::dvec3(20., -20., 13.);
    auto find    = [&](glm::dvec3 point) {
        return FindStrokeSnap(model, clip, {1000, 1000}, screen(point), visible, true);
    };
    auto edge = find(p);
    Check(
        edge && edge->feature_ == SnapFeature::EDGE && glm::distance(edge->position_, p) < 1.e-7,
        "snap perspective vertical edge");
    auto plane  = FreePlane(PrincipalPlane(PlaneSource::XY, model.origin_));
    auto actual = edge->OnSupport(plane, false);
    Check(
        actual == StrokeInput{}.Target(plane, {0, 0, 0}, actual) &&
            std::abs(actual.z - 13.) < 1.e-7 &&
            glm::distance(edge->OnSupport(plane, true), glm::dvec3(20, -20, 0)) < 1.e-7,
        "spatial and projected object snaps");
    auto mid    = find(p - glm::dvec3(0, 0, 13));
    auto vertex = find(p + glm::dvec3(0, 0, 7));
    Check(
        mid && mid->feature_ == SnapFeature::MIDPOINT && vertex &&
            vertex->feature_ == SnapFeature::VERTEX,
        "discrete anchors win");
    Check(
        !FindStrokeSnap(model, clip, {1000, 1000}, screen(p), hidden, true) &&
            !FindStrokeSnap(model, clip, {1000, 1000}, screen(p), visible, false),
        "ignore hidden geometry");
    FaceSnapIndex faces;
    const auto    triangle = [](const SurfaceModel& source, size_t id, auto match) {
        const auto& piece = source.pieces_.at(id);
        for (uint32_t i = 0; i < piece.triangle_faces_.size(); ++i) {
            if (match(piece.planes_.at(piece.triangle_faces_[i]))) {
                return piece.first_ + i;
            }
        }
        return ~0u;
    };
    const auto bottom = [](const auto& plane) { return plane && plane->normal_.z < -.99; };
    const auto base   = triangle(model, 0, bottom);
    auto       pos    = model.origin_ + glm::dvec3(4., 3., -20.);
    auto       face   = faces.Hit(model, base, clip, {1000, 1000}, screen(pos), visible);
    Check(
        face && face->feature_ == SnapFeature::FACE && glm::distance(face->position_, pos) < 1.e-7,
        "snap to visible native face");
    const auto center = model.origin_ + glm::dvec3(0., 0., -20.);
    auto       snap =
        faces.Hit(model, base, clip, {1000, 1000}, screen(center) + glm::dvec2(5., 1.), visible);
    Check(
        snap && snap->feature_ == SnapFeature::CENTER &&
            glm::distance(snap->position_, center) < 1.e-7,
        "face center wins within eight pixels");
    Check(
        !faces.Hit(model, ~0u, clip, {1000, 1000}, screen(center), visible) &&
            !faces.Hit(model, base, glm::dmat4(0.), {1000, 1000}, screen(center), visible),
        "reject stale and singular face picks");
    auto hole = EditSurface(model, {Tool::BORE, Domain::BODY, 0, {0}, 2, 3.});
    Check(
        hole && !faces.Hit(
                    *hole->surface_,
                    triangle(*hole->surface_, 0, bottom),
                    clip,
                    {1000, 1000},
                    screen(center),
                    visible),
        "no phantom face inside trim");
    auto cylinder = EditSurface(model, {Tool::CYLINDER, Domain::BODY, 0, {0}, 2, 20.});
    Check(bool(cylinder), "cylindrical face fixture");
    const auto wall = triangle(*cylinder->surface_, 1, [](const auto& plane) { return !plane; });
    glm::dmat4 side(0.);
    side[1][0]  = .02;
    side[2][1]  = .02;
    side[0][2]  = .01;
    side[3][3]  = 1.;
    auto curved = faces.Hit(*cylinder->surface_, wall, side, {1000, 1000}, {530, 170}, visible);
    Check(
        curved && curved->feature_ == SnapFeature::FACE &&
            glm::distance(curved->position_, model.origin_ + glm::dvec3(-std::sqrt(91.), 3., 33.)) <
                1.e-6,
        "snap to analytic cylinder, not the chord");
    SurfaceOperation op{Tool::SPLINE};
    op.spline_ = SplineMode::THROUGH;
    op.plane_  = PrincipalPlane(PlaneSource::XY, model.origin_);
    op.path_   = {
        {-30, -15},
        {-17,  25},
        { 10,  12},
        { 30,  -5}
    };
    op.depths_ = {0, 18, 9, 2};
    auto v     = EditSurface(model, op);
    Check(bool(v), "curve snap fixture");
    auto pt = v->surface_->exact_->curves_.back().Point(.423).value();
    Check(
        !FindStrokeSnap(*v->surface_, clip, {1000, 1000}, screen(pt), visible, false, false, false),
        "disabled curve snapping must not attract a point");
    auto c = FindStrokeSnap(*v->surface_, clip, {1000, 1000}, screen(pt), visible, false);
    Check(
        c && c->feature_ == SnapFeature::CURVE && glm::distance(c->position_, pt) < 1.e-4,
        "off-plane curve snap");
}

SurfaceVersion CheckSpatialStrokes(const SurfaceModel& model) {
    SurfaceOperation op{Tool::LINE};
    op.plane_        = PrincipalPlane(PlaneSource::YZ, model.origin_);
    const auto plane = FreePlane(*op.plane_);
    glm::dmat4 clip(1.);
    auto       hit = [&](glm::dvec2 mouse, int axis, bool grid = false) {
        return StrokeAxisHit(
            plane, model.origin_, clip, {200, 200}, mouse, {0., 0., 0.}, axis, grid);
    };
    const double c      = std::sqrt(.5);
    auto         sloped = FreePlane({
        model.origin_, {  c,  c, 0.},
         {-.5, .5,  c}
    });
    for (int axis = 0; axis < 3; ++axis) {
        StrokeInput input;
        input.Type('2');
        input.Type('5');
        Check(input.Axis(axis, sloped), "tilted workplane axis");
        glm::dvec3 first(3., -7., 2.);
        auto       point    = input.Target(sloped, first, first);
        auto       expected = sloped.Point3(first);
        expected[axis] += 25.;
        Check(
            glm::distance(sloped.Point3(point), expected) < 1.e-8,
            "model-axis length on tilted plane");
    }
    auto head = hit({100, 25}, 2);
    Check(
        head && glm::distance(*head, glm::dvec3(0, .75, 0)) < 1.e-9, "head-on axis uses screen up");
    clip[0].w        = .5;
    auto perspective = hit({150, 43}, 0);
    Check(
        perspective && glm::distance(*perspective, glm::dvec3(0, 0, 2. / 3.)) < 1.e-9,
        "invert perspective axis");
    Check(hit({150, 43}, 0, true) == glm::dvec3(0, 0, 1), "axis grid snap");
    Check(!hit({310, 100}, 0), "behind camera rejected");
    SplineDraft draft;
    Check(
        draft.Set(op, 0, {0, 0, 0}) && draft.Set(op, 1, {0, 0, 12}) && draft.Step(op, false) &&
            op.depths_.empty() && draft.Step(op, true) && op.StrokePoint(1) == glm::dvec3(0, 0, 12),
        "normal segment undo redo");
    Check(
        draft.Set(op, 2, {20, 0, 12}) && draft.Set(op, 3, {20, 6, 12}) &&
            draft.Set(op, 1, {0, 0, -5}) && draft.Step(op, false) && op.depths_[1] == 12.,
        "spatial point edit history");
    auto line = EditSurface(model, op);
    Check(line && line->surface_->curves_.back().size() == 4, "spatial polyline");
    for (size_t i = 0; i < op.path_.size(); ++i) {
        auto point = glm::dvec3(line->surface_->curves_.back()[i]) + model.origin_;
        Check(
            glm::distance(point, plane.Point3(op.StrokePoint(i))) < 1.e-6,
            "exact polyline position");
    }
    auto malformed = op;
    malformed.depths_.pop_back();
    Check(!EditSurface(model, malformed), "reject truncated heights");
    malformed            = op;
    malformed.depths_[1] = std::numeric_limits<double>::quiet_NaN();
    Check(!EditSurface(model, malformed), "reject NaN height");
    malformed = op;
    malformed.path_.push_back({0., 0.});
    malformed.depths_.push_back(0.);
    auto loop = EditSurface(model, malformed);
    Check(loop && loop->surface_->Regions().empty(), "nonplanar closure has no planar fill");
    op.tool_ = Tool::SPLINE;
    SurfaceVersion version;
    for (auto mode :
         {SplineMode::CONTROL,
          SplineMode::CLOSED_CONTROL,
          SplineMode::CLOSED_THROUGH,
          SplineMode::NATURAL,
          SplineMode::CENTRIPETAL}) {
        op.spline_   = mode;
        version      = EditSurface(*line->surface_, op);
        auto preview = PreviewSpatialSpline(plane, op.StrokePath(), mode);
        Check(version && !preview.line_.empty(), "spatial spline");
        auto& curve = version->surface_->exact_->curves_.back();
        for (size_t i = 0; i < preview.line_.size(); ++i) {
            auto p = curve.Point(double(i) / (preview.line_.size() - 1));
            Check(
                p && glm::distance(*p, plane.Point3(preview.line_[i])) < 1.e-7,
                "3D preview equals commit");
        }
        if (mode == SplineMode::CENTRIPETAL) {
            auto controls = InspectCurve(*version->surface_, version->surface_->curves_.size() - 1);
            Check(
                controls && controls->degree_ == 3 && controls->spans_ == 1 &&
                    controls->poles_.size() == 4,
                "four clicks give one cubic");
            auto t = CAD::CurveParameters(op.StrokePath(), CAD::Parameterization::CENTRIPETAL);
            Check(
                t && DraftPoles(*version->surface_, plane) == preview.poles_,
                "fixed control polygon");
            for (size_t i = 0; i < op.path_.size(); ++i) {
                auto p = curve.Point(t->at(i));
                Check(
                    p && glm::distance(*p, plane.Point3(op.StrokePoint(i))) < 1.e-7,
                    "cubic passes through four spatial clicks");
            }
        }
        if (mode == SplineMode::NATURAL) {
            for (size_t i = 0; i < op.path_.size(); ++i) {
                auto point = curve.Point(curve.Space().Knots()[i + 3]);
                Check(
                    point && glm::distance(*point, plane.Point3(op.StrokePoint(i))) < 1.e-7,
                    "interpolate height");
            }
        }
    }
    return version;
}

SurfaceVersion CheckNaturalCurve(const SurfaceModel& model) {
    SurfaceOperation op{Tool::SPLINE};
    op.plane_                 = PrincipalPlane(PlaneSource::YZ, model.origin_);
    op.spline_                = SplineMode::NATURAL;
    auto             plane    = FreePlane(*op.plane_);
    const glm::dvec2 points[] = {
        {   0,   0},
        { 110, 110},
        { 180, 340},
        { -70, 430},
        {-215,  25},
        { 720, 210}
    };
    SurfaceVersion result;
    for (auto p : points) {
        op.path_.push_back(p);
        if (op.path_.size() < 2) {
            continue;
        }
        result = EditSurface(model, op);
        Check(bool(result), "natural through-point fit");
        auto& curve   = result->surface_->exact_->curves_.back();
        auto  preview = PreviewSpline(plane, op.path_, op.spline_);
        auto& line    = result->surface_->curves_.back();
        Check(line.size() == preview.line_.size(), "matching through-point preview");
        for (size_t i = 0; i < line.size(); ++i) {
            Check(
                glm::distance(glm::dvec3(line[i]) + model.origin_, plane.Point(preview.line_[i])) <
                    1.e-4,
                "committed spline matches preview");
        }
        if (op.path_.size() == 2) {
            continue;
        }
        Check(
            curve.Space().Degree() == 3 && curve.Controls().size() == op.path_.size() + 2,
            "natural cubic basis");
        auto knots = curve.Space().Knots();
        for (size_t i = 0; i < op.path_.size(); ++i) {
            auto t     = knots[i + 3];
            auto left  = curve.Jet(t, 2, true);
            auto right = curve.Jet(t, 2, false);
            Check(
                left && right && glm::distance((*left)[0], plane.Point(op.path_[i])) < 1.e-7,
                "natural curve passes through click");
            if (i == 0 || i + 1 == op.path_.size()) {
                Check(glm::length((*left)[2]) < 1.e-6, "natural end acceleration");
            } else {
                Check(glm::distance((*left)[2], (*right)[2]) < 1.e-6, "C2 interior knot");
            }
        }
    }
    for (auto mode : {SplineMode::NATURAL, SplineMode::CENTRIPETAL}) {
        for (auto p : PreviewSpline(plane, op.path_, mode).line_) {
            Check(p.y < 500. && p.y > -120., "limit overshoot on long last stroke");
        }
    }
    for (size_t count = 2; count <= 6; ++count) {
        auto fresh = op;
        fresh.path_.resize(count);
        fresh.spline_ = SplineMode::CENTRIPETAL;
        auto next     = EditSurface(model, fresh);
        Check(bool(next), "new planar through-point");
        auto info = InspectCurve(*next->surface_, next->surface_->curves_.size() - 1);
        Check(
            info && info->degree_ == std::min<size_t>(3, count - 1) &&
                info->spans_ == (count <= 4 ? 1 : count - 1),
            "short and long stroke spans");
        auto  preview = PreviewSpline(plane, fresh.path_, fresh.spline_);
        auto& samples = next->surface_->curves_.back();
        Check(samples.size() == preview.line_.size(), "new through-point sample count");
        for (size_t i = 0; i < samples.size(); ++i) {
            Check(
                glm::distance(
                    plane.Point(preview.line_[i]), glm::dvec3(samples[i]) + model.origin_) < 1.e-4,
                "new through-point preview equals commit");
        }
    }
    return result;
}

SurfaceVersion CheckSplineModes(const SurfaceModel& model) {
    SurfaceOperation op{Tool::SPLINE};
    op.plane_  = PrincipalPlane(PlaneSource::YZ, model.origin_ + glm::dvec3(4., 2., -1.));
    auto plane = FreePlane(*op.plane_);
    auto path  = std::vector<glm::dvec2>{
        { 0,  0},
        { 1,  3},
        { 6, -2},
        { 9,  2},
        {14,  3}
    };
    SurfaceVersion result;
    for (size_t n = 2; n <= path.size(); ++n) {
        op.path_.assign(path.begin(), path.begin() + n);
        for (auto mode : {SplineMode::THROUGH, SplineMode::CONTROL}) {
            op.spline_   = mode;
            auto preview = PreviewSpline(plane, op.path_, mode);
            auto next    = EditSurface(model, op);
            Check(next && preview.poles_.size() == n, "spline fit");
            const auto& curve = next->surface_->exact_->curves_.back();
            Check(
                curve.Space().Degree() == std::min<size_t>(3, n - 1) &&
                    curve.Controls().size() == n,
                "spline degree");
            const auto& display = next->surface_->curves_.back();
            Check(display.size() == preview.line_.size(), "spline preview count");
            for (size_t i = 0; i < display.size(); ++i) {
                Check(
                    glm::distance(
                        glm::dvec3(display[i]) + model.origin_, plane.Point(preview.line_[i])) <
                        1.e-5,
                    "spline preview changed on confirm");
            }
            double total = 0., length = 0.;
            for (size_t i = 1; i < n; ++i) {
                total += glm::distance(path[i], path[i - 1]);
            }
            for (size_t i = 0; i < n; ++i) {
                if (i) {
                    length += glm::distance(path[i], path[i - 1]);
                }
                auto pole = curve.Controls()[i];
                Check(
                    glm::distance(plane.Point(preview.poles_[i]), glm::dvec3(pole) / pole.w) <
                        1.e-8,
                    "spline control polygon");
                if (mode == SplineMode::CONTROL) {
                    Check(glm::distance(preview.poles_[i], path[i]) < 1.e-8, "spline moved a pole");
                } else {
                    Check(
                        glm::distance(curve.Point(length / total).value(), plane.Point(path[i])) <
                            1.e-7,
                        "through-point miss");
                }
            }
            if (n == path.size()) {
                result = result ? EditSurface(*result->surface_, op) : next;
            }
        }
    }
    Check(
        result && result->surface_->curves_[0] != result->surface_->curves_[1],
        "spline modes identical");
    const auto& source  = *result->surface_;
    const auto  control = InspectCurve(source, 0);
    Check(
        control && control->degree_ == 3 && control->spans_ == 2 && control->length_ &&
            *control->length_ > 14 && control->poles_.size() == 5 && !InspectCurve(source, 2),
        "inspect committed spline");
    SurfaceOperation move{
        Tool::MOVE_POLE, Domain::POINT, 0, {0, 1}
    };
    move.pole_   = control->poles_[1] + glm::dvec3(0, -2, 3);
    auto preview = PreviewPole(source, move);
    auto moved   = EditSurface(source, move);
    Check(
        moved && moved->surface_->curves_[0] == preview && preview != source.curves_[0] &&
            moved->surface_->curves_[1] == source.curves_[1],
        "isolated pole preview");
    const auto after    = InspectCurve(*moved->surface_, 0);
    auto       expected = control->poles_;
    expected[1]         = *move.pole_;
    Check(
        after && after->poles_ == expected && after->length_ != control->length_, "move one pole");
    {
        auto                    exact = std::make_shared<ExactGeometry>(*source.exact_);
        const auto&             curve = exact->curves_[0];
        auto                    knots = curve.Space().Knots();
        std::vector<double>     original(knots.begin(), knots.end());
        auto                    controls = curve.Controls();
        std::vector<glm::dvec4> rational(controls.begin(), controls.end());
        rational[1] *= .625;
        exact->curves_[0] =
            CAD::Curve::Adopt(CAD::Basis(curve.Space()), std::move(rational)).value();
        auto weighted   = source;
        weighted.exact_ = exact;
        auto changed    = EditSurface(weighted, move);
        Check(bool(changed), "rational pole edit");
        const auto& adjusted = changed->surface_->exact_->curves_[0];
        Check(
            adjusted.Controls()[1].w == .625 &&
                std::ranges::equal(original, adjusted.Space().Knots()) &&
                glm::distance(*move.pole_, InspectCurve(*changed->surface_, 0)->poles_[1]) <
                    1.e-8 &&
                PreviewPole(weighted, move) == changed->surface_->curves_[0],
            "rational shape invariants");
    }
    move.ids_[1] = 5;
    Check(!EditSurface(source, move) && PreviewPole(source, move).empty(), "missing pole");
    move.ids_[1]  = 1;
    move.pole_->x = std::numeric_limits<double>::infinity();
    Check(!EditSurface(source, move), "infinite pole");
    move.pole_.reset();
    Check(!EditSurface(source, move), "no pole position");
    op.path_[1] = op.path_[0];
    Check(
        !EditSurface(model, op) && PreviewSpline(plane, op.path_, op.spline_).line_.empty(),
        "coincident poles");
    op.path_   = path;
    op.spline_ = SplineMode(uint8_t(SplineMode::CENTRIPETAL) + 1);
    Check(!EditSurface(model, op), "unknown mode");
    op.spline_ = SplineMode::CONTROL;
    op.tool_   = Tool::LINE;
    Check(!EditSurface(model, op), "spline mode on line");
    return moved;
}

// Compute dT/ds and d²T/ds² independently from cross products.
std::array<glm::dvec3, 4> ArcJet(const CAD::Curve& c, double u, bool left, double sign) {
    auto r = c.Space().Range();
    auto j = c.Jet(std::lerp(r.x, r.y, u), 3, left).value();
    auto v = j[1], a = j[2];
    auto s  = glm::length(v);
    auto b  = glm::cross(v, a);
    auto k  = glm::cross(b, v) / std::pow(s, 4.);
    auto dk = (glm::cross(glm::cross(v, j[3]), v) + glm::cross(b, a)) / std::pow(s, 5.) -
              4. * glm::dot(v, a) * k / std::pow(s, 3.);
    return {j[0], sign * v / s, k, sign * dk};
}

SurfaceVersion CheckBridge(const SurfaceModel& source) {
    SurfaceOperation op{
        Tool::BRIDGE, Domain::EDGE, 0, {0, 1}
    };
    auto& spec    = op.bridge_.emplace();
    spec.ends_[0] = {.73, .8, 2, true};
    spec.ends_[1] = {.26, 1.12, 2, false};
    SurfaceVersion preview;
    for (int i = 0; i < 16; ++i) {
        spec.ends_[0].order_ = i / 4;
        spec.ends_[1].order_ = i % 4;
        preview              = EditSurface(source, op);
        Check(preview && preview->surface_->curves_.size() == 3, "bridge preview");
        const auto& curves = preview->surface_->exact_->curves_;
        Check(curves.back().Space().Degree() == 1 + i / 4 + i % 4, "minimum bridge degree");
        const auto grips = BridgeHandles(source, op);
        Check(bool(grips), "missing bridge handles");
        for (int slot : {0, 1}) {
            const auto& end = spec.ends_[slot];
            auto        a   = ArcJet(
                source.exact_->curves_[slot],
                end.parameter_,
                end.forward_,
                end.forward_ ? 1. : -1.);
            auto b = ArcJet(curves.back(), slot, slot, slot ? -1. : 1.);
            for (int d = 0; d <= end.order_; ++d) {
                Check(glm::distance(a[d], b[d]) < 1.e-7, "bridge derivative mismatch");
            }
            const auto& grip = (*grips)[slot];
            Check(
                glm::distance(glm::dvec3(grip.point_), a[0] - source.origin_) < 1.e-5,
                "offset join grip");
            if (end.order_) {
                auto poles = curves.back().Controls();
                auto tip   = poles[slot ? poles.size() - 2 : 1];
                Check(
                    glm::distance(
                        glm::dvec3(grip.Tip(end)), glm::dvec3(tip) / tip.w - source.origin_) <
                        1.e-5,
                    "tension handle misses Bezier pole");
            } else {
                Check(glm::length(grip.axis_) == 0, "G0 has tangent grip");
            }
            auto range = curves[slot].Space().Range();
            Check(
                glm::distance(a[0], curves[slot].Point(end.forward_ ? range.y : range.x).value()) <
                    1.e-8,
                "trim at join");
        }
    }
    auto combs = BridgeCombs(*preview->surface_, op);
    Check(
        combs.size() == 3 && combs[1].size() == 49 &&
            glm::distance(combs[0].back()[1], combs[1].front()[1]) < 1.e-5 &&
            glm::distance(combs[1].back()[1], combs[2].front()[1]) < 1.e-5,
        "curvature comb junctions");
    spec.trim_ = false;
    auto full  = EditSurface(source, op);
    Check(
        full && full->surface_->curves_[0] == source.curves_[0] &&
            full->surface_->curves_[1] == source.curves_[1] &&
            full->surface_->curves_[2] == preview->surface_->curves_[2],
        "trim changed bridge");
    spec.trim_ = true;
    for (auto& end : spec.ends_) {
        end.forward_ = !end.forward_;
    }
    auto flipped = EditSurface(source, op);
    Check(
        flipped && flipped->surface_->curves_[0].back() == source.curves_[0].back() &&
            flipped->surface_->curves_[1].front() == source.curves_[1].front(),
        "reverse trim");
    spec.ends_[1].order_ = 4;
    Check(!EditSurface(source, op), "invalid continuity");
    spec.ends_[1].order_   = 2;
    spec.ends_[0].tension_ = std::nan("");
    Check(!EditSurface(source, op), "invalid tension");
    spec.ends_[0].tension_   = 1.;
    spec.ends_[0].parameter_ = 1.1;
    Check(!EditSurface(source, op), "invalid join parameter");
    spec.ends_[0].parameter_ = 0.;
    op.tool_                 = Tool::TRIM;
    Check(!EditSurface(source, op), "bridge payload on trim");
    return preview;
}

int main(int argc, char** argv) {
    if (argc == 2 && std::string_view(argv[1]) == "--repeat-audit") {
        try {
            auto start = NewSurface();
            return start ? CheckImportedCapEdits(*start->surface_, true) : 2;
        } catch (const std::exception& error) {
            std::cerr << error.what() << '\n';
            return 2;
        }
    }
    if (argc == 2 && std::string_view(argv[1]) == "--conic-audit") return AuditConicFillets();
    if (argc == 2 && std::string_view(argv[1]) == "--roll-audit") return AuditRollCuts();
    if (argc == 2 && std::string_view(argv[1]) == "--oblique-audit") return AuditObliqueCuts();
    if (argc == 2 && std::string_view(argv[1]) == "--solid-audit") return AuditSolidEdits();
    const auto path =
        std::filesystem::temp_directory_path() /
        ("sr3d-cad-" + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
    if (!std::filesystem::create_directory(path)) {
        std::cerr << "Cannot reserve a unique CAD test directory\n";
        return 1;
    }
    try {
        std::string bytes;
        Check(
            CAD::SaveGeometry(CAD::Box({10, 20, 30}), CAD::GeometryFormat::STEP, bytes),
            "encode box");
        std::ofstream(path / "Box.STP") << bytes;
        auto box = LoadModel(path / "Box.STP");
        Check(box.exact_ && box.geometry_ && !box.source_, "STEP route");
        const auto& model = *box.exact_->surface_;
        auto&       piece = model.pieces_.at(0);
        Check(
            piece.faces_ == 6 && piece.edges_.size() == 12 && piece.points_.size() == 8,
            "box topology");
        Check(piece.triangle_faces_.size() == box.triangles_, "face mapping");
        for (size_t i = 0; i < piece.edges_.size(); ++i) {
            const auto& line = piece.edges_[i];
            const auto frame = BlendGripFrame(model, 0, i);
            Check(bool(frame), "box edge grip frame");
            const auto axis = frame->axis_;
            const auto midpoint = .5f * (line.front() + line.back()) - glm::vec3(piece.center_);
            Check(glm::dot(axis, midpoint) > 0.f &&
                      std::abs(glm::dot(axis, line.back() - line.front())) < 1.e-5f &&
                      std::abs(glm::length(axis) - 1.f) < 1.e-6f,
                  "STEP grip points outward perpendicular to selected edge");
            const auto bevel = frame->Pivot(midpoint, -4.);
            const auto round = frame->Pivot(midpoint, 4.);
            Check(glm::distance(bevel + round, 2.f * midpoint) < 1.e-5f,
                  "signed handle projection");
            for (int k = 0; k < 3; ++k) {
                const auto expected = std::abs(midpoint[k]) > .001f ? 2.f : 0.f;
                Check(std::abs(std::abs(midpoint[k]) - std::abs(bevel[k]) - expected) < 1.e-5f,
                      "chamfer grip bisects equal contact points");
                if (std::abs(midpoint[k]) > .001f)
                    Check(std::abs(std::abs(axis[k]) - std::sqrt(.5f)) < 1.e-6f,
                          "unequal box dimensions must not skew the blend grip");
            }
        }
        Check(!BlendGripFrame(model, 0, 12) && !BlendGripFrame(model, 1, 0), "stale grip indices");
        for (const auto& plane : piece.planes_) {
            Check(
                plane && glm::dot(plane->normal_, plane->origin_ - model.origin_) > 0,
                "outward support");
        }
        auto oblique = OrientedPlane(model.origin_, {1, 1, 0}, {0, 1, 3});
        Check(
            oblique && oblique->Valid() && !OrientedPlane(model.origin_, {1, 2, 3}, {-1, -2, -3}),
            "construction basis");
        SurfaceDraft sketch;
        sketch.work_ = {PlaneSource::CAMERA, *oblique, 32.};
        sketch.BeginDrawing(Tool::LINE, *box.exact_);
        Check(
            sketch.Drawing() && sketch.Active() && sketch.Selected() && sketch.op_.ids_.empty() &&
                sketch.Support(model).snaps_.size() == 1,
            "free plane tool state");
        sketch.op_.path_ = {
            {0,  2},
            {4, -1}
        };
        auto freeLine = EditSurface(model, sketch.op_);
        Check(
            freeLine && glm::distance(
                            glm::dvec3(freeLine->surface_->curves_.back().front()),
                            32. * oblique->Normal() + 2. * oblique->v_) < 1.e-5,
            "line on camera plane");
        sketch.Clear();
        Check(
            !sketch.Selected() && !sketch.support_ && sketch.work_.Locked(),
            "construction plane persists");
        sketch.BeginDrawing(Tool::RECTANGLE, *freeLine);
        auto independent     = sketch.op_;
        independent.profile_ = SurfaceProfile{1, -2, 6, 4, 23, ProfileMode::SEPARATE};
        independent.amount_  = -3.;
        auto plate           = EditSurface(*freeLine->surface_, independent);
        Check(
            plate && plate->surface_->pieces_.size() == 2 &&
                std::abs(plate->surface_->pieces_.back().volume_ - 72.) < 1.e-6,
            "independent inclined prism");
        for (auto p : plate->surface_->pieces_.back().points_) {
            double level = glm::dot(glm::dvec3(p), oblique->Normal());
            Check(
                std::min(std::abs(level - 32.), std::abs(level - 29.)) < 1.e-5,
                "signed prism depth");
        }
        independent.plane_->v_ = independent.plane_->u_;
        Check(!EditSurface(model, independent), "invalid support axes");
        independent.plane_ = oblique;
        independent.ids_   = {0};
        Check(!EditSurface(model, independent), "ambiguous support");
        independent.ids_.clear();
        independent.profile_ = SurfaceProfile{0, 0, 2, 2, 0, ProfileMode::THROUGH};
        independent.amount_  = 0.;
        for (auto source : {PlaneSource::XY, PlaneSource::YZ, PlaneSource::XZ}) {
            auto   basis  = PrincipalPlane(source, model.origin_);
            double length = source == PlaneSource::XY ? 30. : source == PlaneSource::YZ ? 10. : 20.;
            Check(
                basis.Valid() &&
                    basis.Normal() == (source == PlaneSource::XY   ? glm::dvec3(0, 0, 1)
                                       : source == PlaneSource::YZ ? glm::dvec3(1, 0, 0)
                                                                   : glm::dvec3(0, -1, 0)),
                "principal frame");
            basis.origin_ += 100. * basis.Normal();
            independent.plane_ = basis;
            auto punched       = EditSurface(model, independent);
            Check(
                punched &&
                    std::abs(punched->surface_->pieces_[0].volume_ - (6000. - length * 4.)) < 1.e-6,
                "through cut from displaced plane");
        }
        Check(
            SelectionPlane(
                model,
                {
                    Tool::PUSH, Domain::FACE, 0, {0}
        })
                    .has_value() &&
                SelectionPlane(model, {Tool::CORNER, Domain::POINT, 0, {0, 1, 2}}).has_value() &&
                !SelectionPlane(model, {Tool::CORNER, Domain::POINT, 0, {0, 0, 2}}),
            "selection support");
        SurfaceOperation draw{Tool::LINE, Domain::FACE, 0, {0}};
        draw.path_ = {
            {-5, 0},
            { 5, 0}
        };
        auto stroke = EditSurface(model, draw);
        Check(stroke && stroke->surface_->curves_.size() == 1, "draw line");
        draw.path_ = {
            {0, -3},
            {0,  3}
        };
        {
            auto branch = draw;
            branch.path_ = {{5, 3}, {5, 0}};
            auto elbow = EditSurface(*stroke->surface_, branch);
            Check(bool(elbow), "reversed adjoining line");
            auto turn = EditSurface(*elbow->surface_, {Tool::JOIN_CURVES, Domain::EDGE, 0, {0, 1}, 2, 0.});
            Check(turn && turn->surface_->curves_.size() == 1 &&
                      turn->surface_->curves_[0].front() == stroke->surface_->curves_[0].front() &&
                      turn->surface_->curves_[0].back() == elbow->surface_->curves_[1].front(),
                  "join reverses second edge and keeps first orientation");
            branch.path_ = {{5, 0}, {5, -3}};
            auto fork = EditSurface(*elbow->surface_, branch);
            Check(fork && !EditSurface(*fork->surface_, {Tool::JOIN_CURVES, Domain::EDGE, 0, {1, 0, 2}, 2, 0.}) &&
                      fork->surface_->curves_.size() == 3, "reject ambiguous branch without losing sources");
            SurfaceDraft retry;
            for (uint32_t id : {1, 0, 2}) retry.SelectCurve(*fork->surface_, id, true);
            retry.rejected_ = true;
            retry.SelectCurve(*fork->surface_, 2, true);
            Check(!retry.rejected_ && retry.ChangeChain(Tool::JOIN_CURVES) &&
                      EditSurface(*fork->surface_, retry.Evaluation()), "remove branch and retry");
        }
        auto cross = EditSurface(*stroke->surface_, draw);
        Check(bool(cross), "crossing line");
        auto trim = EditSurface(*cross->surface_, {Tool::TRIM, Domain::EDGE, 0, {0}, 2, .25});
        Check(
            trim && trim->surface_->curves_.size() == 2 &&
                std::abs(
                    glm::length(
                        trim->surface_->curves_.back().back() -
                        trim->surface_->curves_.back().front()) -
                    5.) < .001,
            "trim intersection");
        auto bridge = EditSurface(
            *cross->surface_,
            {
                Tool::BRIDGE, Domain::EDGE, 0, {0, 1},
                   2, 1
        });
        Check(bridge && bridge->surface_->curves_.size() == 3, "tangent bridge");
        draw.tool_   = Tool::SPIRAL;
        draw.amount_ = 3;
        auto spiral  = EditSurface(*stroke->surface_, draw);
        Check(spiral && spiral->surface_->curves_.size() == 2, "spiral");
        SurfaceDraft winding;
        winding.op_ = draw;
        winding.BeginStroke();
        auto spiralFit = EditSurface(*stroke->surface_, winding.op_);
        Check(spiralFit && winding.op_.spline_ == SplineMode::NATURAL, "new spiral fit");
        const auto& spiralCurve = spiralFit->surface_->exact_->curves_.back();
        for (int i = 0; i <= 96; ++i) {
            const double t = i / 96., angle = 6. * std::numbers::pi * (t - 1.);
            auto v = draw.path_[1] - draw.path_[0];
            auto uv = draw.path_[0] + t * (std::cos(angle) * v + std::sin(angle) * glm::dvec2(-v.y, v.x));
            auto point = spiralCurve.Point(t);
            Check(point && glm::distance(*point, piece.planes_[0]->Point(uv)) < 1.e-6,
                  "spiral passes through every turn sample");
        }
        draw.tool_ = Tool::SPLINE;
        draw.path_ = {
            {-4,  0},
            {-2,  3},
            { 2, -3},
            { 4,  0}
        };
        auto modes  = CheckSplineModes(model);
        auto spline = EditSurface(*stroke->surface_, draw);
        Check(spline && spline->surface_->curves_.size() == 2, "interpolate curve");
        draw.path_ = {
            { 7,  1},
            { 9, -1},
            {10,  0},
            {13,  2}
        };
        auto firstSpline = EditSurface(model, draw);
        draw.path_       = {
            {-4,  0},
            {-2,  3},
            { 2, -3},
            { 4,  0}
        };
        auto twoSplines = EditSurface(*firstSpline->surface_, draw);
        Check(bool(twoSplines), "paired splines");
        auto             smooth = CheckBridge(*twoSplines->surface_);
        SurfaceOperation straight{
            Tool::BRIDGE, Domain::EDGE, 0, {0, 1}
        };
        auto& config               = straight.bridge_.emplace();
        config.ends_[0].parameter_ = 1.;
        config.ends_[1].forward_   = false;
        Check(bool(EditSurface(*cross->surface_, straight)), "G2 on two lines");
        config.ends_[0].parameter_ = config.ends_[1].parameter_ = .5;
        Check(!EditSurface(*cross->surface_, straight), "zero gap bridge");
        auto splitCurve =
            EditSurface(*spline->surface_, {Tool::SPLIT_CURVE, Domain::EDGE, 0, {1}, 2, .5});
        Check(splitCurve && splitCurve->surface_->curves_.size() == 3, "split curve");
        SurfaceOperation repeat{Tool::LINEAR_ARRAY, Domain::BODY, 0, {0}, 0, 100., 3};
        repeat.rows_   = 2;
        repeat.pitch_  = 47.;
        repeat.extent_ = true;
        auto grid      = EditSurface(model, repeat);
        Check(grid && grid->surface_->pieces_.size() == 6, "two axis array");
        SurfaceOperation feature{Tool::RECTANGLE, Domain::FACE, 0, {0}, 2, 3.};
        feature.profile_ = SurfaceProfile{1., -.5, 3., 4., 15.};
        SurfaceDraft outline;
        outline.op_ = feature;
        outline.FinishOutline(*feature.profile_);
        Check(outline.running_ && outline.op_.Outline() && outline.op_.amount_ == 0. &&
                  outline.DepthMode() == ProfileMode::JOIN_CUT, "face sketch starts as curves");
        auto frame = EditSurface(model, outline.op_);
        Check(frame && frame->surface_->pieces_.size() == 1 && frame->surface_->curves_.size() == 4 &&
                  frame->surface_->Regions().size() == 1 &&
                  frame->surface_->history_.size() == model.history_.size() + 1 &&
                  std::abs(frame->surface_->pieces_.front().volume_ - 6000.) < 1.e-6,
              "four rotated rectangle edges, one operation, no change to stock");
        for (uint32_t side = 0; side < 4; ++side) {
            auto info = InspectCurve(*frame->surface_, side);
            Check(info && info->length_ && std::abs(*info->length_ - (3. + side % 2)) < 1.e-7,
                  "independent rectangle side length");
            auto split = EditSurface(*frame->surface_, {Tool::SPLIT_CURVE, Domain::EDGE, 0, {side}, 2, .5});
            Check(split && split->surface_->curves_.size() == 5 && split->surface_->Regions().size() == 1,
                  "split any side without losing the region");
        }
        SurfaceDraft raise;
        raise.pending_ = Tool::EXTRUDE;
        Check(raise.PickRegion(*frame->surface_, 0, {}, false), "select drawn rectangle");
        raise.op_.amount_ = 5.;
        auto raisedFrame = EditSurface(*frame->surface_, raise.op_);
        Check(raisedFrame && raisedFrame->surface_->pieces_.size() == 2 &&
                  std::abs(raisedFrame->surface_->pieces_.back().volume_ - 60.) < 1.e-5,
              "extrude selected outline");
        SurfaceOperation connect{Tool::JOIN_CURVES, Domain::EDGE, 0, {2, 0, 3, 1}, 2, 0.};
        auto joinedFrame = EditSurface(*frame->surface_, connect);
        Check(joinedFrame && joinedFrame->surface_->curves_.size() == 1 &&
                  joinedFrame->surface_->Regions().size() == 1, "join unordered rectangle into one loop");
        auto joinedInfo = InspectCurve(*joinedFrame->surface_, 0);
        Check(joinedInfo && joinedInfo->closed_ && joinedInfo->can_unjoin_ &&
                  joinedInfo->length_ && std::abs(*joinedInfo->length_ - 14.) < 1.e-7, "joined perimeter");
        auto unjoinedFrame = EditSurface(*joinedFrame->surface_, {Tool::UNJOIN_CURVE, Domain::EDGE, 0, {0}, 2, 0.});
        Check(unjoinedFrame && unjoinedFrame->surface_->curves_.size() == 4 &&
                  unjoinedFrame->surface_->Regions().size() == 1, "separate rectangle again");
        for (auto sample : {joinedFrame, unjoinedFrame}) {
            SurfaceDraft pull;
            pull.pending_ = Tool::EXTRUDE;
            Check(pull.PickRegion(*sample->surface_, 0, {}, false), "pick joined region");
            pull.op_.amount_ = 5.;
            auto solid = EditSurface(*sample->surface_, pull.op_);
            Check(solid && std::abs(solid->surface_->pieces_.back().volume_ - 60.) < 1.e-5,
                  "extrude joined and separated rectangle");
        }
        for (auto ids : std::vector<std::vector<uint32_t>>{{0}, {0, 0}, {0, 2}, {1, 5}}) {
            connect.ids_ = ids;
            Check(!EditSurface(*frame->surface_, connect), "reject invalid curve chains");
        }
        auto badOutline = outline.op_;
        badOutline.amount_ = 1.;
        Check(!EditSurface(model, badOutline), "curve output rejects stale depth");
        auto outer = outline.op_;
        outer.plane_ = PrincipalPlane(PlaneSource::YZ, model.origin_);
        outer.domain_ = Domain::AUTO;
        outer.ids_.clear();
        outer.profile_ = SurfaceProfile{0, 0, 20, 16, 30, ProfileMode::OUTLINE};
        auto outerVersion = EditSurface(model, outer);
        Check(outerVersion && outerVersion->surface_->Regions().size() == 1, "YZ outer rectangle");
        auto inner = outer;
        inner.tool_ = Tool::CIRCLE;
        inner.profile_ = SurfaceProfile{0, 0, 6, 6, 0, ProfileMode::OUTLINE};
        auto nested = EditSurface(*outerVersion->surface_, inner);
        Check(nested && nested->surface_->Regions().size() == 2 &&
                  nested->surface_->curves_.size() == 5 &&
                  std::abs(*InspectCurve(*nested->surface_, 4)->length_ - 6. * std::numbers::pi) < 1.e-6,
              "cached region invalidated by exact circle");
        auto arcs = EditSurface(*nested->surface_, {Tool::UNJOIN_CURVE, Domain::EDGE, 0, {4}, 2, 0.});
        Check(arcs && arcs->surface_->curves_.size() == 8, "separate rational circle into four arcs");
        auto ring = EditSurface(*arcs->surface_, {Tool::JOIN_CURVES, Domain::EDGE, 0, {6, 4, 7, 5}, 2, 0.});
        Check(ring && ring->surface_->curves_.size() == 5 && ring->surface_->Regions().size() == 2,
              "rejoin rational arcs and preserve inner region");
        auto ringInfo = InspectCurve(*ring->surface_, 4);
        Check(ringInfo && ringInfo->closed_ && ringInfo->length_ &&
                  std::abs(*ringInfo->length_ - 6. * std::numbers::pi) < 1.e-6, "preserve ring length");
        {
            // Looking along X at the YZ sketch inside the stock in x-ray mode.
            glm::mat4 projection(0.f);
            projection[1][0] = 2.f / 400;
            projection[2][1] = 2.f / 300;
            projection[0][2] = .01f;
            projection[3][3] = 1;
            std::optional<glm::vec3> grip;
            auto center = PickDrawing(*nested->surface_, projection, {800, 600}, {400, 300},
                                      nullptr, true, true, grip);
            Check(center.region_ && grip && glm::length(*grip) < 1.e-6 &&
                      nested->surface_->Regions()[center.id_].ends_.size() == 1,
                  "small circular region remains selectable in a mixed document");
            auto border = PickDrawing(*nested->surface_, projection, {800, 600}, {406, 300},
                                      nullptr, true, true, grip);
            Check(border.parameter_ && border.id_ == 4 && !grip, "mixed circle rim");
        }
        auto reverseStroke = [](const SurfaceModel& source, uint32_t id) {
            SurfaceOperation reverse{Tool::REVERSE, Domain::EDGE, 0, {id}};
            auto result = EditSurface(source, reverse);
            Check(result && result->surface_->curves_.size() == source.curves_.size() &&
                      result->surface_->Regions().size() == source.Regions().size(),
                  "reverse keeps curve and region counts");
            const auto& before = source.exact_->curves_.at(id);
            const auto& after = result->surface_->exact_->curves_.at(id);
            const auto r = before.Space().Range();
            for (int j = 0; j <= 20; ++j) {
                auto a = before.Point(std::lerp(r.x, r.y, j / 20.));
                auto b = after.Point(std::lerp(r.y, r.x, j / 20.));
                Check(a && b && glm::distance(*a, *b) < 1.e-7, "reverse mirrors native parameter");
            }
            auto original = InspectCurve(source, id);
            auto updated = InspectCurve(*result->surface_, id);
            if (source.curves_.size() == 2)
                Check(original && original->length_ && std::abs(*original->length_ - 17.9366514) < 1.e-5,
                      "SOLID-009 inspector length");
            Check(original && updated && original->length_ && updated->length_ &&
                      std::abs(*original->length_ - *updated->length_) < 1.e-6,
                  "reverse preserves length");
            for (size_t i = 0; i < source.curves_.size(); ++i)
                if (i != id) Check(result->surface_->curves_[i] == source.curves_[i], "unselected curve");
            return result;
        };
        auto reversedLine = reverseStroke(*frame->surface_, 1);
        auto reversedSpline = reverseStroke(*spline->surface_, 1);
        auto reversedCircle = reverseStroke(*nested->surface_, 4);
        {
            const std::vector<std::vector<glm::vec3>> strokes{
                {{-1, 0, 0}, {1, 0, 0}}, {{-1, .04f, 0}, {1, .04f, 0}}, {{-1, 0, 2}, {1, 0, 2}}};
            auto pick = [&](float x, float y, uint32_t id = 1) {
                return ProjectKnot(strokes, glm::mat4(1), {200, 200}, {x, y}, id);
            };
            auto hit = pick(75, 100);
            Check(hit.id_ == 1 && hit.parameter_ && std::abs(*hit.parameter_ - .375) < 1.e-6,
                  "knot stays on selected curve when another is closer");
            Check(!pick(0, 96).parameter_ && !pick(200, 96).parameter_ && !pick(75, 108).parameter_ &&
                      !pick(75, 100, 2).parameter_ && !pick(75, 100, 3).parameter_,
                  "ignore endpoints, distant, clipped and missing knot targets");
        }
        auto refine = [](const SurfaceModel& source, uint32_t id, Tool tool) {
            SurfaceDraft edit;
            edit.curve_ = InspectCurve(source, id);
            if (tool == Tool::INSERT_U) edit.pending_ = tool;
            Check(edit.ChangeCurve(tool, tool == Tool::INSERT_U ? 37.5 : 0.), "start curve refinement");
            auto result = EditSurface(source, edit.Evaluation());
            Check(bool(result), "refine selected curve");
            const auto& before = source.exact_->curves_.at(id);
            const auto& after = result->surface_->exact_->curves_.at(id);
            auto range = before.Space().Range();
            Check(after.Space().Range() == range &&
                      after.Space().Degree() == before.Space().Degree() + (tool == Tool::DEGREE_U) &&
                      after.Controls().size() > before.Controls().size() &&
                      result->surface_->Regions().size() == source.Regions().size(),
                  "refine keeps domain and regions");
            for (int i = 0; i <= 64; ++i) {
                double t = std::lerp(range.x, range.y, i / 64.);
                auto a = before.Point(t), b = after.Point(t);
                Check(a && b && glm::distance(*a, *b) < 1.e-7, "refine keeps geometry");
            }
            auto info = InspectCurve(*result->surface_, id);
            Check(info && info->closed_ == edit.curve_->closed_, "refine keeps closure");
            SurfaceOperation move{Tool::MOVE_POLE, Domain::POINT, 0, {id, 1}};
            move.pole_ = info->poles_[1] + glm::dvec3(.01, 0., 0.);
            Check(bool(EditSurface(*result->surface_, move)), "move refined pole");
            return result;
        };
        auto offsetSample = [](const SurfaceModel& source, std::vector<uint32_t> ids, double distance) {
            SurfaceDraft edit;
            for (auto id : ids) edit.SelectCurve(source, id, true);
            Check(edit.BeginOffset(source) && edit.offset_guide_ && edit.Active() &&
                      !edit.Immediate() && edit.op_.ids_ == ids, "offset grip from selection");
            edit.op_.amount_ = distance;
            auto result = EditSurface(source, edit.op_);
            Check(result && result->surface_->curves_.size() == source.curves_.size() + 1 &&
                      std::equal(source.curves_.begin(), source.curves_.end(), result->surface_->curves_.begin()),
                  "offset keeps original curves");
            return result;
        };
        auto parallelLine = offsetSample(*stroke->surface_, {0}, -2.);
        Check(!EditSurface(*frame->surface_, {Tool::OFFSET_CURVE, Domain::EDGE, 0, {0, 2}, 2, .5}) &&
                  !EditSurface(*frame->surface_, {Tool::OFFSET_CURVE, Domain::EDGE, 0, {0, 0}, 2, .5}) &&
                  !EditSurface(*frame->surface_, {Tool::OFFSET_CURVE, Domain::EDGE, 0, {0}, 2, 0.}),
              "refuse disconnected or duplicate offset inputs and zero distance");
        auto offsetFrame = offsetSample(*frame->surface_, {2, 0, 3, 1}, .5);
        auto insetFrame = offsetSample(*joinedFrame->surface_, {0}, -.5);
        auto offsetCircle = offsetSample(*nested->surface_, {4}, 1.);
        Check(!EditSurface(*spline->surface_, {Tool::OFFSET_CURVE, Domain::EDGE, 0, {1}, 2, .05}),
              "refuse legacy stationary tangent without altering source");
        auto smoothStroke = spline->surface_->history_.back();
        smoothStroke.spline_ = SplineMode::THROUGH;
        auto smoothSource = EditSurface(*stroke->surface_, smoothStroke);
        Check(bool(smoothSource), "through spline for offset");
        auto offsetSpline = offsetSample(*smoothSource->surface_, {1}, .05);
        Check(offsetFrame->surface_->Regions().size() == 2 && insetFrame->surface_->Regions().size() == 2 &&
                  std::abs(*InspectCurve(*offsetFrame->surface_, 4)->length_ - 18.) < 1.e-6 &&
                  std::abs(*InspectCurve(*insetFrame->surface_, 1)->length_ - 10.) < 1.e-6,
              "offset rectangle perimeter and regions");
        Check(std::abs(*InspectCurve(*offsetCircle->surface_, 5)->radius_ - 4.) < 1.e-7,
              "exact YZ circle grows outward");
        for (auto sample : {offsetCircle, parallelLine, offsetSpline}) {
            const auto& curves = sample->surface_->exact_->curves_;
            const auto& before = curves[curves.size() - 2];
            const auto& after = curves.back();
            const double amount = std::abs(sample->surface_->history_.back().amount_);
            auto range = before.Space().Range();
            for (int i = 0; i <= 256; ++i) {
                auto t = std::lerp(range.x, range.y, i / 256.);
                auto jet = before.Jet(t, 1);
                auto p = after.Point(t);
                double tolerance = sample == offsetSpline ? .00012 : 1.e-7;
                Check(p && jet && std::abs(glm::distance(*p, (*jet)[0]) - amount) < tolerance &&
                          std::abs(glm::dot(*p - (*jet)[0], glm::normalize((*jet)[1]))) < tolerance,
                      "offset distance and normal at 257 parameters");
            }
        }
        {
            const auto regions = offsetFrame->surface_->Regions();
            SurfaceDraft wall;
            wall.pending_ = Tool::EXTRUDE;
            const auto index = regions[0].ends_.size() == 2 ? 0u : 1u;
            Check(regions[index].ends_.size() == 2 &&
                  wall.PickRegion(*offsetFrame->surface_, index, {}, false), "select offset rim");
            wall.op_.amount_ = 5.;
            auto rim = EditSurface(*offsetFrame->surface_, wall.op_);
            Check(rim && std::abs(rim->surface_->pieces_.back().volume_ - 40.) < 1.e-5,
                  "extrude offset rim with inner opening");
        }
        Check(SurfaceDrag::Supports(Tool::OFFSET_CURVE), "offset safety search");
        for (auto sample : {nested, joinedFrame}) {
            uint32_t id = sample == nested ? 4 : 0;
            SurfaceOperation trial{Tool::OFFSET_CURVE, Domain::EDGE, 0, {id}, 2, -30.};
            auto evaluate = [&](const SurfaceOperation& op) { return EditSurface(*sample->surface_, op); };
            Check(!evaluate(trial), "manual offset past collapse rejected");
            auto [safe, limit] = SurfaceDrag{.5}.Recover(trial, evaluate);
            Check(safe && limit && std::abs(*limit - (id ? -2.999 : -1.499)) < 1.e-8 &&
                      safe->surface_->history_.back().amount_ == *limit, "offset stops one tick before collapse");
            trial.amount_ = *limit + .25;
            Check(bool(evaluate(trial)), "reverse drag after offset limit");
        }
        auto rebuildSample = [](const SurfaceModel& src, std::vector<uint32_t> ids, CurveRebuild spec) {
            SurfaceDraft draft;
            for (auto id : ids) draft.SelectCurve(src, id, true);
            Check(draft.BeginRebuild() && draft.Active() && draft.running_ && !draft.BeginRebuild(),
                  "rebuild from selection with one evaluation");
            draft.op_.rebuild_ = spec;
            auto result = EditSurface(src, draft.Evaluation());
            Check(result && result->surface_->curves_.size() == src.curves_.size(), "rebuild selected curves");
            auto report = RebuildPreview(*result->surface_);
            Check(report && report->polygons_.size() == ids.size() && std::isfinite(report->deviation_),
                  "rebuild preview report");
            for (auto id : ids) {
                const auto& before = src.exact_->curves_.at(id);
                const auto& after = result->surface_->exact_->curves_.at(id);
                if (spec.method_ == RebuildMethod::POINTS)
                    Check(after.Controls().size() == size_t(spec.points_), "rebuild point count");
                if (spec.method_ == RebuildMethod::EXPLICIT)
                    Check(after.Controls().size() == size_t(spec.degree_ + spec.spans_) &&
                              after.Space().Degree() == unsigned(spec.degree_), "explicit degree and spans");
                auto range = before.Space().Range();
                for (int i = 0; i <= 256; ++i) {
                    auto a = before.Point(std::lerp(range.x, range.y, i / 256.));
                    auto b = after.Point(i / 256.);
                    Check(a && b && glm::distance(*a, *b) <= report->deviation_ + 1.e-8,
                          "reported rebuild deviation");
                    if (i == 0 || i == 256) Check(glm::distance(*a, *b) < 1.e-8, "pinned endpoints");
                }
            }
            if (spec.method_ == RebuildMethod::REFIT)
                Check(report->deviation_ <= spec.tolerance_, "refit bound");
            return result;
        };
        CurveRebuild fit;
        auto refitFrame = rebuildSample(*joinedFrame->surface_, {0}, fit);
        Check(refitFrame->surface_->Regions().size() == 1 &&
                  std::abs(*InspectCurve(*refitFrame->surface_, 0)->length_ - 14.) < 1.e-6, "keep rectangle corners");
        auto pulledFit = EditSurface(*refitFrame->surface_, raise.op_);
        Check(pulledFit && std::abs(pulledFit->surface_->pieces_.back().volume_ - 60.) < 1.e-6,
              "extrude straight cubic spans after refit");
        auto refitSpline = rebuildSample(*smoothSource->surface_, {1, 0}, fit);
        fit.method_ = RebuildMethod::POINTS;
        fit.points_ = 10;
        auto refitCircle = rebuildSample(*nested->surface_, {4}, fit);
        Check(InspectCurve(*refitCircle->surface_, 4)->closed_ && refitCircle->surface_->Regions().size() == 2,
              "closed fitted circle and hole");
        fit.method_ = RebuildMethod::EXPLICIT;
        fit.degree_ = 4;
        fit.spans_ = 3;
        fit.weight_ = 0.;
        auto looseSpline = rebuildSample(*smoothSource->surface_, {1}, fit);
        fit.weight_ = 1.;
        auto tightSpline = rebuildSample(*smoothSource->surface_, {1}, fit);
        Check(RebuildPreview(*tightSpline->surface_)->deviation_ <
                  RebuildPreview(*looseSpline->surface_)->deviation_, "higher weight follows original");
        auto invalidFit = tightSpline->surface_->history_.back();
        invalidFit.rebuild_->degree_ = 17;
        Check(!EditSurface(*smoothSource->surface_, invalidFit), "reject invalid degree");
        invalidFit.rebuild_ = CurveRebuild{};
        invalidFit.ids_ = {0, 4};
        Check(!EditSurface(*nested->surface_, invalidFit), "no partial refit on rational selection");
        auto knotLine = refine(*frame->surface_, 1, Tool::INSERT_U);
        auto knotSpline = refine(*spline->surface_, 1, Tool::INSERT_U);
        auto knotCircle = refine(*nested->surface_, 4, Tool::INSERT_U);
        auto higherLine = refine(*frame->surface_, 1, Tool::DEGREE_U);
        auto higherSpline = refine(*knotSpline->surface_, 1, Tool::DEGREE_U);
        auto higherCircle = refine(*nested->surface_, 4, Tool::DEGREE_U);
        for (double u : {0., 37.5, 100., -2., 110.}) {
            Check(!EditSurface(*knotLine->surface_, {Tool::INSERT_U, Domain::EDGE, 0, {1}, 2, u}),
                  "reject endpoints and full knot");
        }
        Check(!EditSurface(*frame->surface_, {Tool::REVERSE, Domain::EDGE, 0, {0, 1}}) &&
                  !EditSurface(*frame->surface_, {Tool::REVERSE, Domain::EDGE, 0, {4}}),
              "reverse rejects multiple or missing curve IDs");
        auto polygon = outer;
        polygon.tool_ = Tool::HEXAGON;
        polygon.sides_ = 7;
        polygon.profile_ = SurfaceProfile{0, 0, 7, 7, -35, ProfileMode::OUTLINE};
        auto seven = EditSurface(model, polygon);
        Check(seven && seven->surface_->curves_.size() == 7 &&
                  seven->surface_->Regions().size() == 1, "independent polygon sides");
        auto boss        = EditSurface(model, feature);
        Check(
            boss && std::abs(boss->surface_->pieces_[0].volume_ - 6036.) < .001,
            "rectangular boss");
        feature.amount_ = -3;
        auto pocket     = EditSurface(model, feature);
        Check(
            pocket && std::abs(pocket->surface_->pieces_[0].volume_ - 5964.) < .001,
            "blind pocket");
        feature.tool_    = Tool::CIRCLE;
        feature.profile_ = SurfaceProfile{1., 1., 4., 4.};
        auto blind       = EditSurface(model, feature);
        Check(
            blind &&
                std::abs(blind->surface_->pieces_[0].volume_ - (6000. - 12. * std::acos(-1.))) <
                    .001,
            "blind hole");
        feature.amount_ = 3;
        auto pin        = EditSurface(model, feature);
        Check(
            pin &&
                std::abs(pin->surface_->pieces_[0].volume_ - (6000. + 12. * std::acos(-1.))) < .001,
            "pin");
        feature.profile_->mode_ = ProfileMode::THROUGH;
        auto drilled            = EditSurface(model, feature);
        Check(
            drilled && std::abs(
                           drilled->surface_->pieces_[0].volume_ -
                           (6000. - 4. * std::acos(-1.) *
                                        glm::distance(piece.planes_[0]->origin_, model.origin_) *
                                        2.)) < .001,
            "through hole");
        auto tilted = EditSurface(model, {Tool::ROTATE, Domain::BODY, 0, {0}, 1, 27.});
        Check(tilted && EditSurface(*tilted->surface_, feature), "rotated drill");
        feature.tool_           = Tool::HEXAGON;
        feature.profile_->mode_ = ProfileMode::SEPARATE;
        auto hex                = EditSurface(*tilted->surface_, feature);
        Check(hex && hex->surface_->pieces_.size() == 2, "separate hex");
        feature.profile_->width_ = -2.;
        Check(!EditSurface(model, feature), "invalid width");
        Check(
            !SketchHit(
                SketchPlane{
                    {},
                    {1, 0, 0},
                    {0, 0, 1}
        },
                {},
                glm::dmat4(1),
                {800, 600},
                {400, 300},
                false),
            "parallel ray");
        const auto& face = *tilted->surface_->pieces_[0].planes_[0];
        auto        clip = glm::dmat4(1.);
        clip[0][3]       = .001;
        clip[1][3]       = .002;
        clip[2][3]       = -.003;
        clip[2][0]       = .2;
        clip[2][1]       = .1;
        clip[0][0] = clip[1][1] = .03;
        auto screen             = [&](glm::dvec2 uv) {
            auto h = clip * glm::dvec4(face.Point(uv) - model.origin_, 1.);
            return glm::dvec2(400., 300.) + glm::dvec2(400., -300.) * glm::dvec2(h) / h.w;
        };
        auto hit = [&](glm::dvec2 pixel, bool grid = false) {
            return SketchHit(face, model.origin_, clip, {800., 600.}, pixel, grid).value();
        };
        Check(
            glm::distance(hit(screen({1.75, 2.2})), glm::dvec2(1.75, 2.2)) < 1.e-8,
            "perspective sketch projection");
        Check(
            SketchHit(
                face, model.origin_, clip, {800., 600.}, screen({1.8, 2.4}), true, true, .5) ==
                glm::dvec2(2., 2.5),
            "user-defined grid interval");
        Check(hit(screen({0, 0}) + 1.) == glm::dvec2(0), "center snap");
        Check(hit(screen(face.snaps_[0]) + 1.) == face.snaps_[0], "vertex snap");
        Check(hit(screen({1.75, 2.2}), true) == glm::dvec2(2, 2), "grid snap");
        {
            using R = RectangleMode;
            const glm::dvec2 a(2, -1), b(5, 3);
            Check(TraceProfile(Tool::RECTANGLE, a, b, false, R::CENTER) ==
                      SurfaceProfile{2, -1, 6, 8}, "center rectangle full dimensions");
            Check(TraceProfile(Tool::RECTANGLE, a, {0, -5}, true, R::CENTER) ==
                      SurfaceProfile{2, -1, 8, 8}, "reverse center square");
            SurfaceGesture gesture;
            gesture.anchor_ = a;
            gesture.cursor_ = b;
            gesture.press_ = {0, 0};
            gesture.outline_ = TraceProfile(Tool::RECTANGLE, a, b, false, R::THREE_POINT);
            Check(!gesture.FinishProfile(Tool::RECTANGLE, R::THREE_POINT, {10, 0}) &&
                      gesture.rectangle_end_ == b, "drag places only rectangle baseline");
            gesture.second_ = true;
            gesture.press_ = {0, 0};
            gesture.outline_ = TraceProfile(Tool::RECTANGLE, a, b, false, R::THREE_POINT, b);
            Check(!gesture.FinishProfile(Tool::RECTANGLE, R::THREE_POINT, {}) &&
                      gesture.rectangle_end_ == b, "collinear height keeps baseline");
            for (double sign : {-1., 1.}) {
                const auto c = a + glm::dvec2(-4., 3.) * sign * .6 + (b - a) * 1.8;
                gesture.press_ = {0, 0};
                gesture.outline_ = TraceProfile(Tool::RECTANGLE, a, c, false, R::THREE_POINT, b);
                Check(gesture.FinishProfile(Tool::RECTANGLE, R::THREE_POINT, {}) &&
                          std::abs(gesture.outline_->height_ - 3.) < 1.e-9, "signed orthogonal height");
                auto ring = ProfileRing(Tool::RECTANGLE, *gesture.outline_);
                for (auto pt : {a, b})
                    Check(std::ranges::any_of(ring, [&](auto q) { return glm::distance(q, pt) < 1.e-8; }),
                          "base corners stay fixed");
                Check(TraceProfile(Tool::RECTANGLE, a, c, true, R::THREE_POINT, b).height_ == 5.,
                      "rotated square");
                SurfaceOperation prism{Tool::RECTANGLE, Domain::AUTO, 0, {}, 2, 4.};
                prism.plane_ = PrincipalPlane(PlaneSource::XY, model.origin_);
                prism.profile_ = gesture.outline_;
                prism.profile_->mode_ = ProfileMode::SEPARATE;
                auto result = EditSurface(model, prism);
                Check(result && std::abs(result->surface_->pieces_.back().volume_ - 60.) < 1.e-6 &&
                          ReadSurface(*model.source_, result->surface_->history_), "rotated rectangle replay");
            }
        }
        Check(
            TraceProfile(Tool::RECTANGLE, {3, 4}, {1, 10}, true) == SurfaceProfile{0, 7, 6, 6},
            "reverse constrained rectangle");
        Check(
            TraceProfile(Tool::CIRCLE, {0, 0}, {3, 4}, false) == SurfaceProfile{0, 0, 10, 10},
            "diameter");
        feature.profile_ = SurfaceProfile{0, 0, 4, 4, 0, ProfileMode::THROUGH};
        feature.amount_  = 0.;
        Check(bool(EditSurface(model, feature)), "depth-free hex through cut");
        feature.profile_->u_ = 100.;
        Check(!EditSurface(model, feature), "off-body cut");
        feature.profile_->mode_ = ProfileMode::JOIN_CUT;
        feature.amount_         = 2.;
        Check(!EditSurface(model, feature), "off-body join");
        SurfaceOperation drill{Tool::CIRCLE, Domain::FACE, 0, {0}, 2, 0};
        drill.profile_        = SurfaceProfile{0, 0, 2, 2, 0, ProfileMode::THROUGH};
        const auto& capPlanes = pin->surface_->pieces_.front().planes_;
        auto pinTip = piece.planes_.front()->Point({1, 1}) + 3. * piece.planes_.front()->normal_;
        auto cap    = std::ranges::find_if(capPlanes, [&](const auto& p) {
            return p && glm::distance(p->origin_, pinTip) < 1.e-5;
        });
        Check(cap != capPlanes.end(), "analytic circular cap after join");
        drill.ids_       = {uint32_t(cap - capPlanes.begin())};
        auto counterbore = EditSurface(*pin->surface_, drill);
        Check(counterbore && counterbore->surface_->history_.size() == 2, "drill through new boss");
        const double distance =
            glm::distance(piece.planes_.front()->origin_, model.origin_) * 2. + 3.;
        const double volume = pin->surface_->pieces_.front().volume_ - distance * std::acos(-1.);
        Check(
            std::abs(counterbore->surface_->pieces_.front().volume_ - volume) < 1.e-6,
            "exact drilled boss volume");
        Check(WriteSurface(*counterbore->surface_, path / "boss.step"), "boss STEP output");
        auto exportedBoss = LoadModel(path / "boss.step").exact_;
        Check(
            exportedBoss &&
                std::abs(exportedBoss->surface_->pieces_.front().volume_ - volume) < 1.e-6,
            "boss STEP re-import");
        drill.profile_->u_ = 1.2;
        Check(!EditSurface(*pin->surface_, drill), "intersecting boss wall refused");
        Check(
            bool(ReadSurface(bytes, counterbore->surface_->history_)),
            "replay joined then drilled body");
        Check(
            WriteSurface(*drilled->surface_, path / "drilled.step") &&
                LoadModel(path / "drilled.step").exact_,
            "export drill");
        auto push = EditSurface(model, {Tool::PUSH, Domain::FACE, 0, {0}, 2, 2.});
        Check(push && push->surface_->pieces_[0].volume_ > piece.volume_, "offset");
        Check(!EditSurface(model, {Tool::PUSH, Domain::FACE, 0, {999}, 2, 2.}), "invalid face");
        Check(!EditSurface(model, {Tool::ROUND, Domain::EDGE, 0, {0}, 2, 500.}), "invalid round");
        Check(bool(EditSurface(model, {Tool::ROUND, Domain::EDGE, 0, {0}, 2, -1.})), "chamfer");
        auto round = EditSurface(model, {Tool::ROUND, Domain::EDGE, 0, {0}, 2, 1.});
        Check(bool(EditSurface(model, {Tool::CHORD, Domain::EDGE, 0, {0}, 2, 1.})), "chord fillet");
        Check(
            bool(EditSurface(model, {Tool::ANGLED, Domain::EDGE, 0, {0}, 2, 1., 30.})),
            "angled chamfer");
        Check(
            !EditSurface(model, {Tool::ANGLED, Domain::EDGE, 0, {0}, 2, 1., 90.}), "invalid angle");
        Check(round && round->surface_->pieces_[0].faces_ > 6, "fillet");
        Check(piece.faces_ == 6 && model.history_.empty(), "immutable");
        auto array = EditSurface(model, {Tool::LINEAR_ARRAY, Domain::BODY, 0, {0}, 0, 15., 4.});
        Check(array && array->surface_->pieces_.size() == 4, "linear array");
        auto radial =
            EditSurface(*array->surface_, {Tool::RADIAL_ARRAY, Domain::BODY, 1, {1}, 2, 90., 4.});
        Check(radial && radial->surface_->pieces_.size() == 7, "radial array");
        Check(
            !EditSurface(model, {Tool::LINEAR_ARRAY, Domain::BODY, 0, {0}, 0, 15., 9999.}),
            "bounded array");
        Check(!TangentEdges(model, {Tool::ROUND, Domain::EDGE, 0, {0}}).empty(), "tangent chain");
        Check(
            bool(EditSurface(model, {Tool::ASYMMETRIC, Domain::EDGE, 0, {0}, 2, 1., 2.})),
            "asymmetric");
        Check(
            bool(EditSurface(model, {Tool::VARIABLE, Domain::EDGE, 0, {0}, 2, 1., 2.})),
            "variable");
        bool draft = false;
        for (int axis = 0; axis < 3; ++axis) {
            draft |= bool(EditSurface(model, {Tool::DRAFT, Domain::FACE, 0, {0}, axis, 3.}));
        }
        Check(draft, "draft angle");
        auto start = NewSurface();
        Check(start && start->surface_->pieces_.front().faces_ == 6, "new document");
        const auto converted = EditableSolid(*start->surface_);
        Check(converted && !converted->surface_ && converted->certified_solid_.lock() == converted &&
                  converted->cage_->points_.size() == 8 && converted->cage_->offsets_.size() == 7 &&
                  converted->cage_->corners_.size() == 24 && converted->size_ == start->size_,
              "preserve box coordinates and six editable quads");
        std::stop_source cancelled;
        cancelled.request_stop();
        Check(!EditableSolid(*start->surface_, cancelled.get_token()) && start->surface_,
              "cancelled solid conversion preserves source");
        Check(
            WriteSurface(*push->surface_, path / "edited.step") &&
                LoadModel(path / "edited.step").exact_,
            "STEP export");
        for (auto t :
             {Tool::BOX,
              Tool::BALL,
              Tool::CYLINDER,
              Tool::TUBE,
              Tool::DISK,
              Tool::PATCH,
              Tool::MIRROR,
              Tool::SLICE,
              Tool::COPY}) {
            auto result = EditSurface(model, {t, Domain::BODY, 0, {0}, 2, 4.});
            if (!result) {
                std::cerr << "tool " << int(t) << " failed\n";
            }
            Check(result && result->surface_->pieces_.size() == 2, "second piece");
            Check(bool(ReadSurface(*model.source_, result->surface_->history_)), "replay");
            if (t == Tool::DISK) {
                Check(
                    bool(EditSurface(
                        *result->surface_, {Tool::THICKEN, Domain::FACE, 1, {0}, 2, 3.})),
                    "thicken");
            }
            if (t == Tool::COPY) {
                SurfaceDraft pick;
                pick.BeginBoolean(*result->surface_);
                Check(
                    pick.InBoolean() && pick.pending_ && !pick.picking_tools_ &&
                        pick.op_.tool_ == Tool::CUT && !pick.running_,
                    "Boolean opens on target");
                pick.PickBoolean(1, false);
                Check(
                    pick.pending_ && pick.picking_tools_ && pick.op_.targets_ == 1,
                    "pick tools next");
                pick.PickBoolean(0, false);
                Check(
                    !pick.pending_ && pick.running_ && pick.op_.piece_ == 1, "preview after tool");
                // Nested G/R/S must never transform the target or make the
                // committed result depend on a display-space approximation.
                auto       moving       = pick;
                auto       stationary   = ToolPivot(*result->surface_, moving.op_).value();
                const auto volume       = result->surface_->pieces_[0].volume_;
                const auto targetVolume = result->surface_->pieces_[1].volume_;
                auto       place        = [&](Tool mode, int axis, double value) {
                    auto previous = moving.operands_ ? moving.operands_ : result;
                    moving.BeginMotion(mode, axis);
                    moving.MotionAmount(value);
                    Check(
                        moving.running_ && !moving.rejected_ && moving.motion_,
                        "start tool motion");
                    moving.moved_ = PlaceTools(previous, moving.op_, *moving.motion_);
                    Check(bool(moving.moved_), "position the tool");
                    moving.candidate_ = EditSurface(*moving.moved_->surface_, moving.op_);
                    moving.running_   = false;
                    moving.EndMotion(true);
                    Check(
                        !moving.motion_ && moving.InBoolean() && moving.operands_ &&
                            moving.operands_->surface_->pieces_[1].volume_ == targetVolume,
                        "accept placement without committing boolean");
                };
                place(Tool::MOVE, 0, 1.5);
                auto pivot = ToolPivot(*moving.operands_->surface_, moving.op_).value();
                Check(
                    glm::distance(pivot, stationary + glm::dvec3(1.5, 0., 0.)) < 1.e-7 &&
                        ToolPivot(*result->surface_, moving.op_).value() == stationary,
                    "original untouched");
                place(Tool::ROTATE, 2, 90.);
                place(Tool::SCALE, 0, .5);
                Check(
                    std::abs(moving.operands_->surface_->pieces_[0].volume_ - volume / 8.) <
                            1.e-6 &&
                        glm::distance(
                            ToolPivot(*moving.operands_->surface_, moving.op_).value(), pivot) <
                            1.e-7,
                    "scale about moved tool centroid");
                Check(
                    moving.candidate_ && moving.candidate_->surface_->history_.size() ==
                                             result->surface_->history_.size() + 4,
                    "nested transform then cut");
                auto recorded = ReadSurface(*model.source_, moving.candidate_->surface_->history_);
                Check(
                    recorded &&
                        recorded->surface_->pieces_.size() ==
                            moving.candidate_->surface_->pieces_.size() &&
                        std::abs(
                            recorded->surface_->pieces_[0].volume_ -
                            moving.candidate_->surface_->pieces_[0].volume_) < 1.e-6,
                    "placed tool replays");
                {
                    std::vector<ProjectPart> scene(1);
                    auto                     placed = moving.candidate_;
                    scene[0].name_                  = "Placed cutter";
                    scene[0].cage_                  = placed->cage_;
                    scene[0].version_               = placed;
                    Check(SaveProject(scene, path / "placed.sr3d"), "save transformed cutter");
                    auto loaded = LoadProject(path / "placed.sr3d");
                    Check(
                        loaded && loaded->size() == 1 && loaded->front().version_ &&
                            loaded->front().version_->surface_,
                        "open transformed cutter");
                    const auto& before = *placed->surface_;
                    const auto& after  = *loaded->front().version_->surface_;
                    Check(
                        before.history_ == after.history_ &&
                            before.pieces_.size() == after.pieces_.size(),
                        "transformed cutter project history");
                    for (std::size_t i = 0; i < before.pieces_.size(); ++i) {
                        Check(
                            std::abs(before.pieces_[i].volume_ - after.pieces_[i].volume_) < 1.e-6,
                            "transformed cutter volume after reopen");
                    }
                }
                auto last    = moving.operands_;
                auto lastCut = moving.candidate_;
                moving.BeginMotion(Tool::SCALE, 0);
                Check(
                    !moving.running_ && moving.candidate_ == lastCut && moving.moved_ == last,
                    "identity placement retains the evaluated Boolean");
                moving.MotionAmount(0.);
                Check(
                    !moving.running_ && moving.rejected_ &&
                        !PlaceTools(last, moving.op_, *moving.motion_),
                    "reject invalid tool scales");
                moving.EndMotion(false);
                Check(
                    moving.operands_ == last && moving.running_ && !moving.motion_,
                    "cancel one placement");
                moving.CancelBoolean();
                Check(
                    !moving.operands_ && !moving.InBoolean() && !moving.Selected(),
                    "cancel entire boolean");
                glm::mat4 ortho(1.f);
                ortho[0][0] = ortho[1][1] = .01f;
                auto frame = BooleanFrame::Project(*result->surface_, pick.op_, ortho, {800, 800});
                Check(
                    frame && frame->Hit(frame->screen_ + glm::vec2(68, 0)) == 0 &&
                        frame->Hit(frame->screen_ + glm::vec2(0, -68)) == 1 &&
                        frame->Hit(frame->screen_) == -1 &&
                        std::abs(frame->Drag(0, Tool::MOVE, {}).x - .25f) < 1.e-6f,
                    "axis handle and distance use one projection");
                pick.op_.slice_ = true;
                auto sliced     = EditSurface(*result->surface_, pick.op_);
                Check(sliced && sliced->surface_->pieces_.size() == 3, "Boolean slice");
                std::vector<ProjectPart> parts(1);
                parts[0].name_    = "Slice";
                parts[0].cage_    = sliced->cage_;
                parts[0].version_ = sliced;
                Check(SaveProject(parts, path / "slice.sr3d"), "save sliced bodies");
                auto restored = LoadProject(path / "slice.sr3d");
                Check(
                    restored && restored->front().version_->surface_->history_ ==
                                    sliced->surface_->history_,
                    "restore slice");
                auto third =
                    EditSurface(*result->surface_, {Tool::COPY, Domain::BODY, 0, {0}, 0, 2.});
                Check(bool(third), "second tool");
                pick.op_.slice_ = false;
                pick.BeginBoolean(*third->surface_);
                pick.PickBoolean(2, true);
                Check(pick.op_.ids_.size() == 3 && pick.op_.targets_ == 1, "multi tool selection");
                auto shifted = PlaceTools(third, pick.op_, {Tool::ROTATE, 2, 90.});
                Check(
                    shifted && glm::distance(
                                   ToolPivot(*third->surface_, pick.op_).value(),
                                   ToolPivot(*shifted->surface_, pick.op_).value()) < 1.e-7,
                    "two tools rotate about one pivot");
                auto grouped = EditSurface(*third->surface_, pick.op_);
                Check(grouped && grouped->surface_->pieces_.size() == 1, "multi tool cut");
                pick.op_.keep_  = true;
                auto savedTools = EditSurface(*third->surface_, pick.op_);
                Check(
                    savedTools && savedTools->surface_->pieces_.size() == 3, "multi tool preserve");
                auto checkMask = [](const SurfaceVersion& version) {
                    const auto groups = version->display_->Groups();
                    uint32_t   offset = 0, hidden = 0;
                    for (const auto& group : groups) {
                        Check(
                            group.range_.first_ == offset && group.range_.count_ != 0,
                            "contiguous preview slices");
                        if (group.material_index_ == 1) {
                            hidden += group.range_.count_;
                        }
                        offset += group.range_.count_;
                    }
                    Check(
                        offset == version->display_->Indices().size() &&
                            hidden ==
                                version->surface_->history_.back().RetainedTools().size() * 36,
                        "only retained cubes use a hidden material slot");
                };
                checkMask(savedTools);
                auto swapped = pick;
                swapped.SwapBoolean();
                Check(
                    swapped.op_.ids_ == std::vector<uint32_t>{0, 2, 1} &&
                        swapped.op_.targets_ == 2 && swapped.op_.piece_ == 0 && swapped.running_,
                    "swap complete operand sets");
                swapped.SwapBoolean();
                Check(swapped.op_ == pick.op_, "swapping twice preserves input order");
                swapped.CancelBoolean();
                Check(
                    !swapped.Active() && !swapped.engaged_ && !swapped.InBoolean() &&
                        swapped.op_.ids_ == std::vector<uint32_t>{1, 0} &&
                        swapped.op_.piece_ == 1 && swapped.op_.tool_ == Tool::MOVE,
                    "cancel restores original preselection");
                pick.picking_tools_ = false;
                pick.PickBoolean(1, true);
                Check(
                    !pick.running_ && pick.pending_ && !pick.op_.targets_, "removing last target");
                pick.PickBoolean(1, false);
                Check(pick.running_ && pick.op_.ids_.front() == 1, "restore target");
                pick.op_.targets_ = 2;
                auto many         = EditSurface(*third->surface_, pick.op_);
                Check(many && many->surface_->pieces_.size() == 3, "two targets cut");
                checkMask(many);
                Check(
                    pick.op_.RetainedTools() == std::vector<uint32_t>{1},
                    "tool index shifts after erasing target zero");
                parts.front().version_ = many;
                parts.front().cage_    = many->cage_;
                Check(SaveProject(parts, path / "multi.sr3d"), "save multi target");
                auto replay = LoadProject(path / "multi.sr3d");
                Check(
                    replay &&
                        replay->front().version_->surface_->history_ == many->surface_->history_,
                    "replay multi target");
                pick.op_.targets_ = 4;
                Check(!EditSurface(*third->surface_, pick.op_), "reject invalid group");
                for (auto boolean : {Tool::UNION, Tool::CUT, Tool::INTERSECT}) {
                    auto merged = EditSurface(
                        *result->surface_,
                        {
                            boolean, Domain::BODY, 0, {0, 1},
                               2, 1.
                    });
                    Check(merged && merged->surface_->pieces_.size() == 1, "boolean");
                    SurfaceOperation keep{
                        boolean, Domain::BODY, 0, {0, 1},
                           2, 1.
                    };
                    keep.keep_    = true;
                    auto withTool = EditSurface(*result->surface_, keep);
                    Check(withTool && withTool->surface_->pieces_.size() == 2, "keep tool");
                }
            }
        }
        Check(bool(EditSurface(model, {Tool::BORE, Domain::BODY, 0, {0}, 2, 1.})), "bore");
        for (auto tool : {Tool::SCALE, Tool::BORE, Tool::CORNER, Tool::VARIABLE, Tool::G2,
                          Tool::CHORD, Tool::CONIC, Tool::ASYMMETRIC, Tool::ANGLED, Tool::CHAMFER}) {
            Check(SurfaceDrag::Constrain(tool, false, -3000) == 1 &&
                      SurfaceDrag::Constrain(tool, false, 0) == 1 &&
                      SurfaceDrag::Constrain(tool, false, 2) == 2, "positive pointer range");
        }
        for (auto tool : {Tool::ROUND, Tool::EXTRUDE, Tool::PUSH, Tool::SLICE}) {
            Check(SurfaceDrag::Constrain(tool, false, -3000) == -3000 &&
                      SurfaceDrag::Constrain(tool, false, 0) == 0, "preserve signed drag");
        }
        Check(SurfaceDrag::Constrain(Tool::DRAFT, false, -90000) == -89999 &&
                  SurfaceDrag::Constrain(Tool::DRAFT, false, 90000) == 89999,
              "signed draft limit");
        auto tinyScale = EditSurface(model, {Tool::SCALE, Domain::BODY, 0, {0}, 2, .001});
        Check(tinyScale && !EditSurface(model, {Tool::SCALE, Domain::BODY, 0, {0}, 2, 0.}),
              "smallest scale drag and invalid explicit zero");
        Check(
            bool(EditSurface(model, {Tool::EXTRUDE, Domain::EDGE, 0, {0}, 2, 4.})), "edge extrude");
        auto                    u = CAD::Basis::Uniform(2, 3).value();
        std::vector<glm::dvec4> points;
        for (int i = 0; i < 9; ++i) {
            points.emplace_back(i % 3, i / 3, i == 4 ? 1. : 0., 1.);
        }
        CAD::Geometry patch;
        patch.surfaces_.push_back(CAD::Surface::Nurbs(u, u, points));
        Check(CAD::SaveGeometry(patch, CAD::GeometryFormat::IGES, bytes), "encode patch");
        std::ofstream(path / "patch.iges") << bytes;
        auto iges = LoadModel(path / "patch.iges");
        Check(iges.exact_ && iges.exact_->surface_->pieces_[0].points_.size() == 9, "IGES route");
        auto raised =
            EditSurface(*iges.exact_->surface_, {Tool::MOVE, Domain::POINT, 0, {4}, 2, 3.});
        Check(raised && raised->size_[2] > iges.extents_[2], "control net");
        Check(
            WriteSurface(*raised->surface_, path / "edited.igs") &&
                LoadModel(path / "edited.igs").exact_,
            "IGES export");
        for (auto t :
             {Tool::SPLIT_U,
              Tool::SPLIT_V,
              Tool::INSERT_U,
              Tool::INSERT_V,
              Tool::DEGREE_U,
              Tool::DEGREE_V,
              Tool::REVERSE}) {
            Check(
                bool(EditSurface(*raised->surface_, {t, Domain::FACE, 0, {0}, 2, 50.})),
                "patch topology");
        }
        for (auto t : {Tool::INSERT_U, Tool::INSERT_V, Tool::SPLIT_U, Tool::SPLIT_V, Tool::WEIGHT}) {
            const bool weight = t == Tool::WEIGHT;
            SurfaceOperation trial{t, weight ? Domain::POINT : Domain::FACE, 0, {0}, 2, 0.};
            Check(!EditSurface(*raised->surface_, trial), "reject explicit zero patch parameter");
            for (int input : {-1000, 105000}) {
                auto ticks = SurfaceDrag::Constrain(t, false, input);
                Check(ticks == (input < 0 ? 1 : weight ? 100000 : 99999), "patch parameter stop");
                trial.amount_ = ticks * .001;
                auto result = EditSurface(*raised->surface_, trial);
                Check(result && result->surface_->history_.back() == trial, "patch limit survives edit");
            }
        }
        Check(
            bool(EditSurface(*raised->surface_, {Tool::WEIGHT, Domain::POINT, 0, {4}, 2, 2.})),
            "weight");
        auto raisedLine = EditSurface(*raised->surface_, freeLine->surface_->history_.back());
        Check(
            raisedLine && EditSurface(*raisedLine->surface_, plate->surface_->history_.back()),
            "construction on IGES with no solid");
        std::ofstream(path / "tri.obj") << "v 0 0 0\nv 1 0 0\nv 0 1 0\nf 1 2 3\n";
        auto tri = LoadModel(path / "tri.obj");
        Check(tri.geometry_ && tri.source_ && !tri.exact_, "OBJ route");
#ifndef NXR_DISABLE_CAD
        XOS::Nerion::ModelLoader engine;
        CAD::Geometry            assembly;
        assembly.bodies_.push_back(CAD::Box({10, 20, 30}));
        glm::dmat4 pose(1.);
        pose[3].x                 = 35.;
        assembly.assembly_.parts_ = {
            {   "block", {0},                                                  {}},
            {"assembly",  {}, {{0, glm::dmat4(1.), "first"}, {0, pose, "second"}}}
        };
        Check(CAD::SaveGeometryFile(assembly, path / "assembly.step"), "STEP assembly encode");
        auto        assembled = engine.Load(path / "assembly.step");
        const auto& nodes     = assembled.scene_->Children();
        Check(nodes.size() == 2 && assembled.cad_->Instances().size() == 2, "assembly instances");
        auto first  = std::dynamic_pointer_cast<XOS::Nerion::Mesh>(nodes[0]);
        auto second = std::dynamic_pointer_cast<XOS::Nerion::Mesh>(nodes[1]);
        Check(
            first && second && first->GetGeometry() == second->GetGeometry() &&
                std::abs((*first->matrix_)[12] - (*second->matrix_)[12]) == 35.f,
            "shared placement");
        auto editAssembly = LoadModel(path / "assembly.step");
        Check(
            editAssembly.exact_ && editAssembly.exact_->surface_->pieces_.size() == 2 &&
                editAssembly.extents_[0] == 45.f,
            "editable assembly");
        std::ofstream(path / "profile.dxf") << "0\nSECTION\n2\nENTITIES\n0\nLINE\n10\n0\n20\n4\n30"
                                               "\n0\n11\n5\n21\n0\n31\n0\n0\nENDSEC\n0\nEOF\n";
        auto dxf = engine.Load(path / "profile.dxf");
        Check(
            dxf.cad_ && dxf.cad_->curves_.size() == 1 && dxf.scene_->Children().size() == 1,
            "Nerion DXF");
        auto guide = LoadModel(path / "profile.dxf");
        Check(guide.exact_ && guide.geometry_->IsLine() && !guide.triangles_ &&
                  guide.exact_->surface_->pieces_.empty() && guide.exact_->surface_->curves_.size() == 1 &&
                  guide.extents_[0] == 5 && guide.extents_[1] == 4 &&
                  guide.exact_->surface_->origin_ == glm::dvec3(2.5, 2., 0.), "standalone DXF line");
        SurfaceOperation curtain{Tool::EXTRUDE, Domain::AUTO, 0, {0}, 2, 8.};
        curtain.source_ = ExtrudeSource::CURVE;
        auto sheetFromLine = EditSurface(*guide.exact_->surface_, curtain);
        Check(sheetFromLine && sheetFromLine->surface_->pieces_.size() == 1 &&
                  sheetFromLine->surface_->pieces_[0].kind_ == SurfaceKind::PATCH,
              "open DXF curve extrudes a sheet");
        std::ofstream(path / "bad.iges") << "not a model";
        bool invalid = false;
        try {
            (void)engine.Load(path / "bad.iges");
        } catch (const std::invalid_argument&) {
            invalid = true;
        }
        Check(invalid && !LoadModel(path / "bad.iges").geometry_, "invalid CAD rejection");
        auto stepScene = engine.Load(path / "Box.STP");
        Check(
            stepScene.cad_ && stepScene.cad_->bodies_.size() == 1 &&
                stepScene.scene_->Children().size() == 1,
            "Nerion STEP");
        auto igesScene = engine.Load(path / "edited.igs");
        Check(
            igesScene.cad_ && igesScene.cad_->surfaces_.size() == 1 &&
                igesScene.scene_->Children().size() == 1,
            "Nerion IGES");
        const auto root    = std::filesystem::path(__FILE__).parent_path().parent_path();
        const auto samples = root.parent_path() / "app/sr3d/examples/surface";
        auto plateFile = LoadModel(samples / "mounting-plate.dxf");
        Check(plateFile.exact_ && plateFile.geometry_->IsLine() && plateFile.triangles_ == 0,
              "DXF mounting plate import");
        const auto& plateSketch = *plateFile.exact_->surface_;
        CheckPrimitiveGrips(plateSketch);
        CheckPrimitiveGrips(*start->surface_);
        Check(plateSketch.origin_ == glm::dvec3(120., 212., 0.) && plateSketch.curves_.size() == 6 &&
                  plateSketch.Regions().size() == 3, "DXF outline and both circular regions");
        const auto plateRegions = plateSketch.Regions();
        const auto plateOutline = std::ranges::find_if(plateRegions, [](const auto& region) {
            return region.ends_.size() == 3;
        });
        Check(plateOutline != plateRegions.end() && plateOutline->Contains(plateOutline->plane_.Local(plateSketch.origin_)) &&
                  !plateOutline->Contains(plateOutline->plane_.Local({108., 212., 0.})) &&
                  !plateOutline->Contains(plateOutline->plane_.Local({132., 212., 0.})), "DXF bore positions");
        {
            const glm::vec2 extent(800, 600);
            auto mesh = std::make_shared<PickMesh>(plateFile.exact_->cage_);
            for (float zoom : {10.f, 2.f}) {
                glm::mat4 clip(1.f);
                clip[0][0] = zoom / 400;
                clip[1][1] = zoom / 300;
                PickView query(mesh, glm::mat4(1), clip, extent, false);
                std::optional<glm::vec3> grip;
                auto pick = [&](float x, float y, bool edges = true, bool faces = true) {
                    return PickDrawing(plateSketch, clip, extent, {400 + x * zoom, 300 - y * zoom},
                                       &query, edges, faces, grip);
                };
                auto center = pick(0, 0);
                Check(center.region_ && center.id_ == plateOutline - plateRegions.begin() &&
                          grip && glm::length(*grip) < 1.e-5, "plate center grip");
                auto left = pick(-12, 0);
                auto right = pick(12, 0);
                Check(left.region_ && right.region_ && left.id_ != right.id_ &&
                          left.id_ != center.id_ && right.id_ != center.id_, "hole interiors at both zooms");
                SurfaceDraft pair;
                pair.pending_ = Tool::EXTRUDE;
                Check(pair.PickRegion(plateSketch, left.id_, {}, false) &&
                          pair.PickRegion(plateSketch, right.id_, {}, true), "extend bore selection");
                pair.op_.amount_ = zoom == 2.f ? -6. : 6.;
                auto posts = EditSurface(plateSketch, pair.op_);
                Check(posts && posts->surface_->pieces_.size() == 2, "two circular extrusions");
                for (const auto& post : posts->surface_->pieces_) {
                    Check(std::abs(post.volume_ - 54. * std::numbers::pi) < 1.e-5 &&
                              std::abs(std::abs(post.center_.x) - 12.) < 1.e-5 &&
                              std::abs(post.center_.z - pair.op_.amount_ / 2) < 1.e-5,
                          "bore extrusion volume and direction");
                }
                Check(pick(15, 0).parameter_ && !grip, "circle boundary clears grip");
                auto near = pick(15.5, 0, false);
                Check(near.region_ && near.id_ == center.id_, "face filter through curve halo");
                Check(pick(15 + 2 / zoom, 0).parameter_.has_value(), "edge band");
                auto inside = pick(15 + 4 / zoom, 0);
                Check(inside.region_ && inside.id_ == center.id_, "profile behind halo");
                Check(pick(12, 0, false).id_ == right.id_, "face filter at bore");
                Check(pick(20 + 8 / zoom, 0).parameter_.has_value(), "outer contour forgiving pick");
                Check(!pick(0, 0, true, false).region_, "edge filter excludes regions");
                Check(pick(15 + 4 / zoom, 0, true, false).parameter_.has_value(), "edge-only halo");
                clip[1][1] *= .75f;
                clip[0][3] = .01f;
                clip[1][2] = .02f;
                PickView tilted(mesh, glm::mat4(1), clip, extent, false);
                const glm::vec3 target(12, 0, 0);
                auto cursor = ProfileScreen(clip, target, extent);
                auto bore = PickDrawing(plateSketch, clip, extent, cursor, &tilted, true, true, grip);
                Check(bore.region_ && bore.id_ == right.id_ && grip &&
                          glm::distance(target, *grip) < .0001f, "oblique bore grip");
                clip[3][2] = 2.f;
                auto clipped = PickDrawing(plateSketch, clip, extent, cursor, nullptr, true, true, grip);
                Check(!clipped.region_ && !clipped.parameter_ && !grip, "clipped profile in xray");
            }
        }
        SurfaceOperation extension{Tool::LINE};
        extension.plane_ = PrincipalPlane(PlaneSource::XY, plateSketch.origin_);
        extension.path_ = {{0., 0.}, {2., 2.}};
        auto continued = EditSurface(plateSketch, extension);
        Check(continued && continued->display_->IsLine() && continued->surface_->curves_.size() == 7,
              "continue drawing on imported DXF");
        SurfaceOperation rect{Tool::RECTANGLE, Domain::AUTO, 0, {}, 2, 5.};
        rect.plane_ = extension.plane_;
        rect.profile_ = SurfaceProfile{0, 0, 10, 8, 0, ProfileMode::SEPARATE};
        auto block = EditSurface(plateSketch, rect);
        Check(block && std::abs(block->surface_->pieces_.at(0).volume_ - 400.) < 1.e-6,
              "free sketch on imported drawing");
        rect.profile_->mode_ = ProfileMode::THROUGH;
        Check(!EditSurface(plateSketch, rect), "cannot cut without a target");
        for (auto tool : {Tool::BOX, Tool::CYLINDER, Tool::BALL, Tool::PATCH, Tool::TUBE, Tool::DISK}) {
            SurfaceOperation create{tool, Domain::BODY, 0, {0}, 2, 10.};
            auto added = EditSurface(plateSketch, create);
            Check(added && added->surface_->pieces_.size() == 1 &&
                      added->surface_->curves_.size() == 6 &&
                      glm::length(added->center_) < 1.e-4 &&
                      glm::length(added->surface_->pieces_[0].center_) < 1.e-4 &&
                      glm::length(added->surface_->pieces_[0].reach_) < 9.,
                  "place first primitive at drawing center");
        }
        SurfaceDraft firstBody;
        firstBody.pending_ = Tool::EXTRUDE;
        Check(firstBody.PickRegion(plateSketch, uint32_t(plateOutline - plateRegions.begin()), {}, false) &&
                  firstBody.engaged_ && SelectionPlane(plateSketch, firstBody.op_) &&
                  firstBody.ExtrudeTargets(plateSketch).empty(), "first body needs no target");
        firstBody.op_.amount_ = 6.;
        auto plateVersion = EditSurface(plateSketch, firstBody.op_);
        const double netVolume = 6. * (40. * 24. - 18. * std::numbers::pi);
        Check(plateVersion && plateVersion->surface_->pieces_.size() == 1 &&
                  std::abs(plateVersion->surface_->pieces_[0].volume_ - netVolume) < 1.e-5,
              "first extrusion retains both bores");
        Check(WriteSurface(*plateVersion->surface_, path / "plate.step"), "DXF to STEP");
        auto fromStep = LoadModel(path / "plate.step").exact_;
        Check(fromStep && fromStep->surface_->curves_.size() == 6 &&
                  glm::distance(fromStep->surface_->origin_, glm::dvec3(120., 212., 3.)) < 1.e-5 &&
                  std::abs(fromStep->surface_->pieces_.front().volume_ - netVolume) < 1.e-5,
              "STEP retains the off-origin plate and sketch");
        CheckStepEdits(samples / "flange.step", true, path);
        CheckStepEdits(samples / "hub.step", false, path);
        auto       flange  = engine.Load(samples / "flange.step");
        Check(flange.cad_ && flange.cad_->bodies_.at(0).Counts().faces_ > 6, "Nerion trimmed body");
        auto native = engine.Load(root / "turbo-shape/solid/splines.step");
        Check(
            native.cad_ && native.cad_->surfaces_.size() == 2 && native.cad_->curves_.size() == 2 &&
                native.scene_->Children().size() == 4,
            "Nerion mixed spline scene");
        auto wires = engine.Load(root / "turbo-shape/solid/entities.iges");
        Check(wires.cad_ && wires.scene_->Children().size() == 2, "Nerion curves");
        auto drawing = LoadModel(root / "turbo-shape/solid/entities.iges");
        Check(drawing.exact_ && drawing.geometry_->IsLine() && !drawing.triangles_ &&
                  drawing.exact_->surface_->curves_.size() == 2 &&
                  drawing.geometry_->Indices().size() == 2 * (drawing.vertices_ - 2),
              "standalone IGES curves have independent line segments");
        auto canopy = engine.Load(samples / "canopy.iges");
        Check(canopy.cad_ && canopy.cad_->surfaces_.size() == 1, "Nerion canopy");
        auto obj = engine.Load(samples / "saddle.obj");
        Check(
            obj.cad_ && obj.scene_->Children().size() == 1 &&
                LoadModel(samples / "saddle.obj").exact_,
            "NURBS OBJ");
        Check(
            !XOS::Nerion::SurfaceLoader::Decode(
                "v 0 0 0\ncstype bspline\ndeg 2 2\nsurf 0 1 0 1 1 2 3\nend\n"),
            "incomplete OBJ");
        Check(!engine.Load(path / "tri.obj").cad_, "Nerion conventional OBJ");
#endif
        AioModel state;
        state.EndImport(box);
        state.Apply(Command::MODE, int(Mode::EDIT));
        Check(state.Get().SurfaceEditing() && !state.Get().MeshEditing(), "exact editor");
        state.Apply(Command::MODE, int(Mode::SCULPT));
        Check(state.Get().SurfaceEditing(), "sculpt blocked");
        state.Apply(Command::MODE, int(Mode::OBJECT));
        state.EndImport(tri);
        state.Apply(Command::MODE, int(Mode::EDIT));
        Check(!state.Get().SurfaceEditing() && state.Get().MeshEditing(), "mesh editor");
        SurfaceOperation knife{Tool::LINE, Domain::FACE, 0, {0}};
        knife.knife_     = true;
        auto&  facePlane = start->surface_->pieces_[0].planes_[0].value();
        double radius    = facePlane.size_.x * .5;
        knife.path_      = {
            {-radius, 0},
            { radius, 0}
        };
        auto snap = BoundarySnap(*start->surface_, knife, {radius - .2, 1.2});
        Check(
            snap && glm::distance(*snap, glm::dvec2(radius, 1.2)) < 1.e-8,
            "snap boundary away from midpoint");
        {
            const auto& model = *start->surface_;
            auto diagonal = BoundarySnap(model, knife, {radius - .2, 1.2}, {1., 1.});
            Check(diagonal && glm::distance(*diagonal, glm::dvec2(radius, 1.4)) < 1.e-8,
                  "locked direction reaches exact trim");
            Check(!BoundarySnap(model, knife, {radius + .2, 0.}, {0., 1.}),
                  "axis parallel outside face cannot snap to edge extension");
            // 10 pixels/mm in the local face frame. A 7 mm grid misses the 20 mm edge.
            glm::dmat4 frame(1.);
            frame[0] = glm::dvec4(facePlane.u_, 0.);
            frame[1] = glm::dvec4(facePlane.v_, 0.);
            frame[2] = glm::dvec4(facePlane.normal_, 0.);
            frame[3] = glm::dvec4(facePlane.origin_ - model.origin_, 1.);
            auto clip = glm::inverse(frame);
            clip[0] /= 40.;
            clip[1] /= 40.;
            clip[2] /= 40.;
            clip[3] = glm::dvec4(glm::dvec3(clip[3]) / 40., 1.);
            const glm::dvec2 extent(800.);
            const glm::dvec3 anchor(-radius, 0., 0.);
            StrokeInput lock;
            auto pick = [&](double x, double y) {
                return KnifeBoundaryHit(model, knife, facePlane, lock, anchor, clip, extent, {x, y});
            };
            Check(SketchHit(facePlane, model.origin_, clip, extent, {596., 400.}, true, true, 7.) ==
                      glm::dvec2(21., 0.), "grid misses trim");
            Check(pick(596., 400.) == glm::dvec2(radius, 0.) && !pick(592., 400.),
                  "edge overrides grid inside seven pixels only");
            int axis = 0;
            while (axis < 3 && std::abs(facePlane.u_[axis]) < .999) ++axis;
            Check(axis < 3 && lock.Axis(axis, facePlane, true) &&
                      pick(597., 427.) == glm::dvec2(radius, 0.), "axis snap ignores lateral drift");
            lock = {};
            lock.values_[1] = "0";
            Check(pick(596., 400.) == glm::dvec2(radius, 0.), "locked angle snap");
            lock.values_[0] = "39.6";
            Check(!pick(596., 400.), "typed length has precedence");
            for (auto tool : {Tool::LINE, Tool::SPLINE}) {
                SurfaceDraft draw;
                auto& op = draw.op_;
                op = knife;
                op.tool_ = tool;
                if (tool == Tool::SPLINE) op.spline_ = SplineMode::THROUGH;
                op.path_.clear();
                auto set = [&](glm::dvec3 point) {
                    Check(draw.spline_.Set(op, draw.NextStrokeIndex(), point), "place knife point");
                    draw.RefreshStroke(&model);
                };
                set({-radius + .5, 0., 0.});
                Check(draw.FixKnifeStart() && !draw.running_ && draw.NextStrokeIndex() == 0,
                      "missed start immediately requests replacement");
                set({-radius, 0., 0.});
                Check(op.path_.size() == 1 && draw.ContinueKnife(), "replace missed start");
                set({0., 4., 0.});
                set({radius, 0., 0.});
                const auto valid = op.path_;
                Check(draw.KnifeComplete() && draw.spline_.Set(op, 0, {-radius + 1., 0., 0.}),
                      "drag start off edge");
                draw.RefreshStroke(&model);
                Check(draw.FixKnifeStart() && !draw.running_ && !draw.KnifeComplete(),
                      "no kernel preview for bad start");
                set({-radius, 0., 0.});
                Check(op.path_ == valid && draw.running_ && EditSurface(model, op),
                      "repair preserves bends and endpoint");
                Check(draw.spline_.Step(op, false), "undo start repair");
                draw.RefreshStroke(&model);
                Check(draw.FixKnifeStart() && draw.spline_.Step(op, true), "redo start repair");
                draw.RefreshStroke(&model);
                Check(draw.KnifeComplete() && op.path_ == valid, "restored complete seam");
                op.knife_ = false;
                draw.RefreshStroke(&model);
                Check(!draw.FixKnifeStart() && draw.NextStrokeIndex() == 3 && draw.running_,
                      "leaving knife restores drawing");
            }
        }
        auto cutFace = EditSurface(*start->surface_, knife);
        Check(
            cutFace && cutFace->surface_->pieces_[0].faces_ == 7 &&
                cutFace->surface_->curves_.empty() &&
                std::abs(
                    cutFace->surface_->pieces_[0].volume_ - start->surface_->pieces_[0].volume_) <
                    1.e-6,
            "bounded knife");
        auto bent = knife;
        bent.path_.insert(bent.path_.begin() + 1, {0., 6.});
        auto bentFace = EditSurface(*start->surface_, bent);
        Check(bentFace && bentFace->surface_->pieces_[0].faces_ == 7 &&
                  bentFace->surface_->pieces_[0].edges_.size() == 16, "polyline knife");
        auto curved = bent;
        curved.tool_ = Tool::SPLINE;
        curved.spline_ = SplineMode::THROUGH;
        auto curvedFace = EditSurface(*start->surface_, curved);
        Check(curvedFace && curvedFace->surface_->pieces_[0].faces_ == 7, "spline knife");
        {
            SurfaceDraft draft;
            auto& op = draft.op_;
            op = knife;
            op.path_.clear();
            auto& edit = draft.spline_;
            Check(edit.Set(op, 0, {-radius, 0., 0.}) && edit.Set(op, 1, {0., 6., 0.}),
                  "knife bend");
            draft.RefreshStroke(&*start->surface_);
            Check(draft.ContinueKnife() && !draft.KnifeComplete() && !draft.running_ &&
                      draft.StrokeAnchor() == op.StrokePoint(1), "continue from bend");
            Check(edit.Set(op, 2, {radius, 0., 0.}), "knife finish");
            draft.RefreshStroke(&*start->surface_);
            Check(draft.KnifeComplete() && draft.running_ && edit.Step(op, false), "undo cut");
            draft.RefreshStroke(&*start->surface_);
            Check(draft.ContinueKnife() && edit.Step(op, true, draft.ContinueKnife()) &&
                      op.path_ == bent.path_, "redo endpoint after bend");
            draft.RefreshStroke(&*start->surface_);
            draft.rejected_ = true;
            Check(draft.StrokeAnchor() == op.StrokePoint(1), "retry from last bend");
        }
        for (uint32_t face = 0; face < 6; ++face) {
            const auto& plane = *start->surface_->pieces_[0].planes_[face];
            for (auto mode : {SplineMode::LEGACY, SplineMode::THROUGH, SplineMode::CONTROL}) {
                auto stroke = mode == SplineMode::LEGACY ? bent : curved;
                stroke.spline_ = mode;
                stroke.ids_[0] = face;
                for (int direction = 0; direction < 2; ++direction) {
                    std::reverse(stroke.path_.begin(), stroke.path_.end());
                    auto version = EditSurface(*start->surface_, stroke);
                    auto verify = [&](const SurfaceVersion& v) {
                        Check(v && v->surface_->pieces_[0].faces_ == 7, "knife topology");
                        const auto& body = std::get<CAD::Body>(v->surface_->exact_->shapes_[0]);
                        const auto target = plane.Point(glm::dvec2(0., mode == SplineMode::CONTROL ? 3. : 6.));
                        bool found = false;
                        for (size_t e = 0; e < body.Counts().edges_; ++e) {
                            for (double t : {0., .5, 1.}) {
                                auto q = body.Shell().EdgePoint(e, t);
                                if (q && glm::distance(*q, target) < 1.e-6) found = true;
                            }
                        }
                        Check(found && std::abs(body.Volume() - 64000.) < 1.e-6, "knife geometry");
                    };
                    verify(version);
                    if (face || direction) continue;
                    Project scene(1);
                    scene[0].name_ = "Knife";
                    scene[0].cage_ = version->cage_;
                    scene[0].version_ = version;
                    Check(SaveProject(scene, path / "knife.sr3d"), "save knife");
                    auto loaded = LoadProject(path / "knife.sr3d");
                    Check(loaded && loaded->size() == 1 && loaded->front().version_ &&
                              loaded->front().version_->surface_->history_ == version->surface_->history_,
                          "knife history");
                    verify(loaded->front().version_);
                    Check(WriteSurface(*version->surface_, path / "knife.step"), "export knife");
                    verify(LoadModel(path / "knife.step").exact_);
                }
            }
        }
        for (double y : {30., -30., 39., -39., 40., -40., 50., -50.}) {
            SurfaceDraft draw;
            auto& bow = draw.op_;
            bow = curved;
            bow.path_.clear();
            const auto* source = start->surface_.get();
            auto add = [&](glm::dvec3 p) {
                Check(draw.spline_.Set(bow, draw.NextStrokeIndex(), p), "place control knife point");
                draw.RefreshStroke(source);
            };
            add({-radius, 0., 0.});
            add({0., y, 0.});
            Check(draw.running_ && !EditSurface(*source, bow), "outside through point rejected");
            draw.rejected_ = true;
            draw.running_ = false;
            Check(draw.SetSplineMode(SplineMode::CONTROL, source) && draw.ContinueKnife() &&
                      !draw.running_ && !draw.rejected_, "Tab resumes with exterior pole");
            add({radius, 0., 0.});
            Check(draw.KnifeComplete() && bow.path_.size() == 3 && bow.path_[1].y == y,
                  "retain external control point when finishing");
            auto result = EditSurface(*source, bow);
            if (std::abs(y) >= 40.) {
                Check(!result, "tangent and outside knife rejected");
                continue;
            }
            Check(result && result->surface_->pieces_.front().faces_ == 7, "external pole knife");
            Check(WriteSurface(*result->surface_, path / "bow.step"), "export external pole");
            auto read = LoadModel(path / "bow.step").exact_;
            Check(read && read->surface_->pieces_.front().faces_ == 7, "reopen external pole");
            const auto& body = std::get<CAD::Body>(read->surface_->exact_->shapes_[0]);
            const auto midpoint = facePlane.Point(glm::dvec2(0., y * .5));
            bool found = false;
            for (size_t e = 0; e < body.Counts().edges_; ++e) {
                auto q = body.Shell().EdgePoint(e, .5);
                if (q && glm::distance(*q, midpoint) < 1.e-6) found = true;
            }
            Check(found && std::abs(body.Volume() - 64000.) < 1.e-6, "external pole STEP geometry");
        }
        auto zig = knife;
        zig.path_ = {{-radius, 0.}, {-6., 5.}, {6., -5.}, {radius, 0.}};
        auto zigFace = EditSurface(*start->surface_, zig);
        Check(zigFace && zigFace->surface_->pieces_[0].edges_.size() == 17, "two bends");
        zig.path_ = {{-radius, 0.}, {10., 10.}, {-10., 10.}, {radius, 0.}};
        Check(!EditSurface(*start->surface_, zig), "reject self-crossing knife");
        curved.path_[1].y = radius * 1.25;
        Check(!EditSurface(*start->surface_, curved), "reject overshooting spline knife");
        knife.path_[1].x = radius * .5;
        Check(!EditSurface(*start->surface_, knife), "knife cannot overcut");
        {
            SurfaceDraft retry;
            auto& op = retry.op_;
            op = {Tool::LINE, Domain::FACE, 0, {0}};
            op.knife_ = true;
            auto& history = retry.spline_;
            Check(history.Set(op, 0, {-radius, 0., 0.}) &&
                      history.Set(op, 1, {1.5 * radius, 3., 0.}) &&
                      !EditSurface(*start->surface_, op), "outside knife endpoint rejected");
            retry.rejected_ = true;
            const auto anchor = retry.StrokeAnchor();
            Check(anchor == op.StrokePoint(0) && retry.RetryingKnife(), "retry from knife start");
            retry.stroke_.values_[0] = std::to_string(2. * radius);
            retry.stroke_.values_[1] = "0";
            const auto point = retry.stroke_.Target(facePlane, anchor, op.StrokePoint(1));
            Check(history.Set(op, 1, point) && EditSurface(*start->surface_, op) &&
                      op.path_.size() == 2, "typed retry cuts to opposite boundary");
            Check(history.Step(op, false) && !EditSurface(*start->surface_, op) &&
                      history.Step(op, true) && EditSurface(*start->surface_, op),
                  "undo and redo replacement endpoint");
            op.knife_ = false;
            Check(retry.StrokeAnchor() == point && history.Set(op, 2, {2., 4., 0.}) &&
                      history.Step(op, false), "resume polyline at second endpoint");
            op.knife_ = true;
            Check(!history.CanRedo(op) && !history.Step(op, true) && op.path_.size() == 2,
                  "cannot redo a third point into knife");
            op.knife_ = false;
            Check(history.Step(op, true) && op.path_.size() == 3, "polyline redo remains intact");
            Check(history.Step(op, false) && history.Set(op, 1, {radius, 0., 8.}) &&
                      history.Step(op, false), "undo spatial edit");
            op.knife_ = true;
            Check(!history.Step(op, true) && op.depths_.empty(), "no off-plane redo in knife");
            op.knife_ = false;
            Check(history.Step(op, true) && history.Set(op, 1, point), "restore flat point");
            op.knife_ = true;
            Check(!history.Step(op, false) && op.depths_.empty(), "no off-plane undo in knife");
        }
        CheckReferenceStroke(*start);
        {
            using C = Command;
            SurfaceDraft pick;
            pick.op_      = {Tool::PUSH, Domain::FACE, 0, {0}};
            pick.engaged_ = true;
            pick.ApplyFilter(2, false);
            Check(
                pick.op_.ids_ == std::vector<uint32_t>{0} && pick.op_.domain_ == Domain::FACE &&
                    pick.FilterName() == Domain::EDGE && pick.engaged_,
                "filter preserves selection and popup");
            pick.op_.ids_ = SurfaceSelectionIds(*start->surface_, pick, C::SURFACE_ADJACENT);
            Check(pick.op_.ids_.size() == 5, "a cube face grows by one adjacent ring");
            auto inverse = SurfaceSelectionIds(*start->surface_, pick, C::SURFACE_INVERT);
            Check(inverse.size() == 1 && inverse.front() != 0, "only the opposite face remains");
            pick.op_ = {Tool::ROUND, Domain::EDGE, 0, {0}};
            Check(
                SurfaceSelectionIds(*start->surface_, pick, C::SURFACE_INVERT).size() == 11,
                "invert edge selection");
            auto copy = EditSurface(*start->surface_, {Tool::COPY, Domain::BODY, 0, {0}, 0, 55.});
            Check(copy && copy->surface_->pieces_.size() == 2, "copy body for viewport");
            pick.op_ = {Tool::MOVE, Domain::BODY, 0, {0}};
            Check(
                ChangeVisibility(pick, 2, C::SURFACE_HIDE, int(SurfaceHide::SELECTED)) &&
                    !pick.Selected(),
                "hide clears selection");
            Check(
                SurfaceSelectionIds(*copy->surface_, pick, C::SURFACE_ALL) ==
                    std::vector<uint32_t>{1},
                "A skips hidden geometry");
            SurfaceDisplay viewport;
            auto           subset = viewport.Resolve(copy, pick.hidden_);
            Check(
                viewport.Resolve(copy, pick.hidden_) == subset && subset != copy &&
                    subset->surface_->pieces_[0].triangle_faces_.empty() &&
                    subset->surface_->pieces_[1].first_ == 0 &&
                    subset->surface_->pieces_[1].faces_ == 6 &&
                    subset->cage_->corners_.size() * 2 == copy->cage_->corners_.size() &&
                    subset->cage_->offsets_.back() == subset->cage_->corners_.size() &&
                    std::ranges::all_of(
                        subset->cage_->corners_,
                        [&](auto i) { return i < subset->cage_->points_.size(); }),
                "compact display excludes hidden body and retains the original piece id");
            Check(
                ChangeVisibility(pick, 2, C::SURFACE_SHOW_PIECE, 1) &&
                    viewport.Resolve(copy, pick.hidden_)->cage_->corners_.empty() &&
                    SurfaceSelectionIds(*copy->surface_, pick, C::SURFACE_ALL).empty(),
                "all hidden is a valid viewport");
            Check(
                viewport.Resolve(copy, {}) == copy && copy->surface_->pieces_[0].faces_ == 6,
                "unhide restores original geometry");
            Check(
                RemapVisibility({0, 1}, {Tool::DELETE_PIECE, Domain::BODY, 0, {0}}) ==
                    std::vector<uint8_t>{1},
                "delete remaps visibility");
            SurfaceOperation cut{
                Tool::CUT, Domain::BODY, 1, {1, 0}
            };
            Check(
                RemapVisibility({0, 0, 1}, cut) == std::vector<uint8_t>({0, 1}),
                "boolean removes earlier operand");
            cut.keep_ = true;
            Check(
                RemapVisibility({0, 0, 1}, cut) == std::vector<uint8_t>({0, 0, 1}),
                "kept operand preserves indices");
        }
        CheckDrawingSnaps(*start->surface_);
        auto naturalVersion = CheckNaturalCurve(*start->surface_);
        auto ringVersion    = CheckDrawingRegions(*start->surface_);
        CheckCircularInput(facePlane);
        CheckSurfaceHandles();
        CheckEdgeAndSlice(*start->surface_);
        CheckImportedCapEdits(*start->surface_);
        auto conicRound = CheckConicFillet(*start->surface_);
        auto faceExtrusion = CheckFaceExtrusion(*start->surface_);
        auto pickedCut = CheckPickedCut(*start->surface_);
        auto circular = CheckCircularStrokes(*start->surface_, path);
        auto batchVersion   = CheckRegionBatch(*start->surface_);
        auto closed         = CheckClosedStrokes(*start->surface_);
        {
            auto&            box = *start->surface_;
            SurfaceOperation select{Tool::MOVE, Domain::BODY, 0, {0}};
            Check(
                ConvertSurfaceSelection(box, select, Domain::EDGE).size() == 12 &&
                    ConvertSurfaceSelection(box, select, Domain::POINT).empty(),
                "body conversion");
            select.ids_    = ConvertSurfaceSelection(box, select, Domain::FACE);
            select.domain_ = Domain::FACE;
            Check(
                select.ids_.size() == 6 &&
                    ConvertSurfaceSelection(box, select, Domain::EDGE).empty(),
                "closed shell boundary");
            select.domain_ = Domain::EDGE;
            select.ids_    = {0};
            select.ids_    = ConvertSurfaceSelection(box, select, Domain::FACE);
            select.domain_ = Domain::FACE;
            Check(
                select.ids_.size() == 2 &&
                    ConvertSurfaceSelection(box, select, Domain::EDGE).size() == 6,
                "adjacent face boundary");
            SurfaceDraft d;
            d.ApplyFilter(5, false);
            Check(d.filter_ == SurfaceDraft::kAll, "all filters");
            d.query_  = "LINE";
            auto list = SurfaceChoices(box, d);
            Check(
                !list.empty() && list.front().command_ == Command::SURFACE_DRAW &&
                    list.front().value_ == int(Tool::LINE),
                "find line");
            for (auto [query, mode] : {std::pair{"CORNER RECTANGLE", RectangleMode::CORNER},
                                      {"CENTER RECTANGLE", RectangleMode::CENTER},
                                      {"THREE POINT RECTANGLE", RectangleMode::THREE_POINT}}) {
                d.query_ = query;
                list = SurfaceChoices(box, d);
                Check(list.size() == 1 && list[0].command_ == Command::SURFACE_RECTANGLE &&
                          list[0].value_ == int(mode), "rectangle mode search");
            }
            d.query_ = "CURVE";
            list     = SurfaceChoices(box, d);
            Check(
                list.size() >= 2 && list[0].command_ == Command::SURFACE_CURVE_DRAW &&
                    list[0].value_ == int(SplineMode::THROUGH) &&
                    list[1].value_ == int(SplineMode::CONTROL),
                "find curve");
        }
        SurfaceDraft search;
        search.op_ = {Tool::ROUND, Domain::EDGE, 0, {0}, 2, 0.};
        Check(
            search.Allows(Domain::EDGE) && search.Allows(Domain::FACE) &&
                !search.Allows(Domain::POINT) && !search.BodyFirst(0) && search.BodyFirst(1),
            "mixed drill down");
        search.Filter(Domain::EDGE, false);
        search.Filter(Domain::FACE, true);
        search.Clear();
        Check(
            !search.BodyFirst(0) && search.Allows(Domain::EDGE) && search.Allows(Domain::FACE),
            "combined filter");
        search.op_    = {Tool::ROUND, Domain::EDGE, 0, {0}, 2, 0.};
        search.query_ = "FILLET SHELL";
        auto shellChoices = SurfaceChoices(model, search);
        Check(shellChoices.size() == 1 && shellChoices.front().command_ == Command::SURFACE_TOOL &&
                  shellChoices.front().value_ == int(Tool::ROUND), "shell fillet preserves edge scope");
        auto noEdges = search;
        noEdges.op_.ids_.clear();
        Check(SurfaceChoices(model, noEdges).empty(), "shell fillet requires an edge");
        search.query_ = "CHAMFER";
        Check(
            SurfaceMatches(model, search) == std::vector{Tool::CHAMFER, Tool::ANGLED},
            "command filter");
        Check(!ReadSurface("invalid"), "invalid exchange file");
        Project project;
        for (auto version :
             {round,
              raised,
              radial,
              drilled,
              hex,
              splitCurve,
              grid,
              plate,
              smooth,
              bridge,
              modes}) {
            auto& row    = project.emplace_back();
            row.cage_    = version->cage_;
            row.version_ = version;
            row.name_    = "CAD";
        }
        auto mesh     = std::make_shared<Cage>();
        mesh->points_ = {
            {0, 0, 0},
            {1, 0, 0},
            {0, 1, 0}
        };
        mesh->corners_ = {0, 1, 2};
        mesh->offsets_ = {0, 3};
        auto& mixed    = project.emplace_back();
        mixed.name_    = "Mesh";
        mixed.cage_    = mesh;
        {
            auto        legacy   = project;
            const auto& current  = *modes->surface_;
            auto        previous = ReadSurface(
                *current.source_, std::span(current.history_).first(current.history_.size() - 1));
            Check(bool(previous), "replay before pole edit");
            legacy[10].cage_    = previous->cage_;
            legacy[10].version_ = previous;
            Check(SaveProject(legacy, path / "v24.sr3d"), "save spline project");
            auto loaded = LoadProject(path / "v24.sr3d");
            Check(
                loaded &&
                    loaded->at(10).version_->surface_->history_ == previous->surface_->history_ &&
                    loaded->at(10).version_->surface_->curves_ == previous->surface_->curves_,
                "restore before pole edit");
        }
        {
            auto periodic        = project;
            for (const auto& sample : {plateFile.exact_, plateVersion, frame, raisedFrame, nested, seven,
                                       reversedLine, reversedSpline, reversedCircle, spiral, spiralFit,
                                       joinedFrame, unjoinedFrame, arcs, ring, parallelLine, offsetFrame, insetFrame,
                                       offsetCircle, offsetSpline, refitFrame, refitSpline, refitCircle, looseSpline,
                                       tightSpline, knotLine, knotSpline, knotCircle, higherLine, higherSpline, higherCircle}) {
                auto record = project;
                record[10].cage_ = sample->cage_;
                record[10].version_ = sample;
                Check(SaveProject(record, path / "plate.sr3d"), "save curve source project");
                std::ifstream saved(path / "plate.sr3d", std::ios::binary);
                uint32_t version = 0;
                saved.seekg(sizeof(uint32_t));
                saved.read(reinterpret_cast<char*>(&version), sizeof(version));
                const bool refined = std::ranges::any_of(sample->surface_->history_, &SurfaceOperation::RefineCurve);
                const bool chain = std::ranges::any_of(sample->surface_->history_, &SurfaceOperation::ChainEdit);
                const bool offset = std::ranges::any_of(sample->surface_->history_, [](const auto& op) {
                    return op.tool_ == Tool::OFFSET_CURVE;
                });
                const bool rebuilt = std::ranges::any_of(sample->surface_->history_, [](const auto& op) {
                    return op.rebuild_.has_value();
                });
                Check(saved && (version == 42) == rebuilt, "rebuild project version");
                Check(saved && (version == 41) == (offset && !rebuilt), "offset project version");
                Check(saved && (version == 40) == (chain && !offset && !rebuilt), "curve chain project version");
                Check(saved && (version == 39) == (refined && !chain), "refinement project version");
                Check(rebuilt || offset || chain || refined || (version == 38) == std::ranges::any_of(
                          sample->surface_->history_, [](const auto& op) { return op.Outline() || op.ReverseCurve() ||
                              (op.tool_ == Tool::SPIRAL && op.spline_ == SplineMode::NATURAL); }),
                      "outline format selected only when needed");
                auto opened = LoadProject(path / "plate.sr3d");
                Check(opened && opened->at(10).version_->surface_->history_ == sample->surface_->history_ &&
                          opened->at(10).version_->display_->IsLine() == sample->display_->IsLine() &&
                          opened->at(10).version_->surface_->curves_ == sample->surface_->curves_,
                      "curve-only and extruded projects reopen");
            }
            periodic[0].cage_    = cutFace->cage_;
            periodic[0].version_ = cutFace;
            auto history         = std::span<const SurfaceOperation>(closed->surface_->history_);
            auto original =
                ReadSurface(*closed->surface_->source_, history.first(history.size() - 1));
            Check(bool(original), "restore original loop");
            periodic[10].cage_    = original->cage_;
            periodic[10].version_ = original;
            Check(SaveProject(periodic, path / "v26.sr3d"), "save strokes without extrusions");
            auto previous = LoadProject(path / "v26.sr3d");
            Check(
                previous &&
                    previous->at(10).version_->surface_->history_ == original->surface_->history_ &&
                    previous->at(10).version_->surface_->sections_[0].Contains({0, 0}),
                "restore region from earlier strokes");
            periodic[10].cage_    = closed->cage_;
            periodic[10].version_ = closed;
            Check(SaveProject(periodic, path / "closed.sr3d"), "save periodic");
            auto loaded = LoadProject(path / "closed.sr3d");
            Check(
                loaded && loaded->at(0).version_->surface_->pieces_[0].faces_ == 7 &&
                    loaded->at(0).version_->surface_->history_.back().knife_ &&
                    loaded->at(10).version_->surface_->pieces_.size() == 2 &&
                    loaded->at(10).version_->surface_->history_ == closed->surface_->history_ &&
                    loaded->at(10).version_->surface_->curves_ == closed->surface_->curves_,
                "periodic round trip");
            periodic[10].cage_    = naturalVersion->cage_;
            periodic[10].version_ = naturalVersion;
            Check(SaveProject(periodic, path / "natural.sr3d"), "save natural through-point");
            auto natural = LoadProject(path / "natural.sr3d");
            Check(
                natural && natural->at(10).version_->surface_->curves_ ==
                               naturalVersion->surface_->curves_,
                "natural spline replay");
            auto shortSpline = naturalVersion->surface_->history_.back();
            shortSpline.path_.resize(4);
            shortSpline.spline_ = SplineMode::CENTRIPETAL;
            auto planar         = EditSurface(*start->surface_, shortSpline);
            Check(bool(planar), "planar single span");
            periodic[10].cage_    = planar->cage_;
            periodic[10].version_ = planar;
            Check(SaveProject(periodic, path / "planar.sr3d"), "save planar single span");
            auto flat = LoadProject(path / "planar.sr3d");
            Check(
                flat && flat->at(10).version_->surface_->history_ == planar->surface_->history_ &&
                    flat->at(10).version_->surface_->curves_ == planar->surface_->curves_,
                "v29 planar replay");
            auto spatial          = CheckSpatialStrokes(*start->surface_);
            periodic[10].cage_    = spatial->cage_;
            periodic[10].version_ = spatial;
            Check(SaveProject(periodic, path / "spatial.sr3d"), "save spatial stroke");
            auto replay = LoadProject(path / "spatial.sr3d");
            Check(
                replay &&
                    replay->at(10).version_->surface_->curves_ == spatial->surface_->curves_ &&
                    replay->at(10).version_->surface_->history_ == spatial->surface_->history_ &&
                    replay->at(0).version_->surface_->history_.back().knife_,
                "v29 mixed spatial replay");
            periodic[10].cage_    = ringVersion->cage_;
            periodic[10].version_ = ringVersion;
            Check(SaveProject(periodic, path / "rings.sr3d"), "save drawing");
            auto rings = LoadProject(path / "rings.sr3d");
            Check(
                rings &&
                    rings->at(10).version_->surface_->history_ == ringVersion->surface_->history_ &&
                    rings->at(10).version_->surface_->Regions().size() == 2 &&
                    std::abs(rings->at(10).version_->surface_->pieces_.back().volume_ - 1200.) <
                        1.e-6,
                "v28 drawing replay");
            periodic[10].cage_    = batchVersion->cage_;
            periodic[10].version_ = batchVersion;
            Check(SaveProject(periodic, path / "slots.sr3d"), "save combined extrusion");
            auto slots = LoadProject(path / "slots.sr3d");
            Check(
                slots &&
                    slots->at(10).version_->surface_->history_ ==
                        batchVersion->surface_->history_ &&
                    slots->at(10).version_->surface_->Regions().size() == 2 &&
                    std::abs(slots->at(10).version_->surface_->pieces_[0].volume_ - 60000.) < 1.e-5,
                "replay multi-region extrusion and boolean");
            periodic[10].cage_ = faceExtrusion->cage_;
            periodic[10].version_ = faceExtrusion;
            Check(SaveProject(periodic, path / "face.sr3d"), "save two-sided face extrusion");
            auto faceProject = LoadProject(path / "face.sr3d");
            Check(faceProject && faceProject->at(10).version_->surface_->history_ ==
                faceExtrusion->surface_->history_, "face extrusion v33 replay");
            SurfaceOperation directed{Tool::EXTRUDE, Domain::FACE, 0, {0}, 2, 5., 2.};
            directed.extrude_axis_ = .6 * facePlane.u_ + .8 * facePlane.normal_;
            auto prism = EditSurface(*start->surface_, directed);
            Check(bool(prism), "directed extrusion fixture");
            periodic[10].cage_ = prism->cage_;
            periodic[10].version_ = prism;
            Check(SaveProject(periodic, path / "directed.sr3d"), "save directed extrusion");
            auto loadedPrism = LoadProject(path / "directed.sr3d");
            Check(loadedPrism && loadedPrism->at(10).version_->surface_->history_.back() == directed &&
                      std::abs(loadedPrism->at(10).version_->surface_->pieces_[1].volume_ - 8960.) < 1.e-6,
                  "directed extrusion v35 replay");
            Check(WriteSurface(*prism->surface_, path / "directed.step"), "export directed extrusion");
            auto stepPrism = LoadModel(path / "directed.step").exact_;
            Check(stepPrism && stepPrism->surface_->pieces_.size() == 2 &&
                      std::abs(stepPrism->surface_->pieces_[1].volume_ - 8960.) < 1.e-6,
                  "directed extrusion STEP replay");
            auto taper = directed;
            taper.extrude_axis_.reset();
            taper.extrude_draft_ = 10.;
            taper.secondary_ = 0.;
            auto tapered = EditSurface(*start->surface_, taper);
            Check(bool(tapered), "drafted face fixture");
            periodic[10].cage_ = tapered->cage_;
            periodic[10].version_ = tapered;
            Check(SaveProject(periodic, path / "tapered.sr3d"), "save drafted extrusion");
            auto loadedTaper = LoadProject(path / "tapered.sr3d");
            const auto volume = tapered->surface_->pieces_[1].volume_;
            Check(loadedTaper && loadedTaper->at(10).version_->surface_->history_.back() == taper &&
                      std::abs(loadedTaper->at(10).version_->surface_->pieces_[1].volume_ - volume) < 1.e-6,
                  "drafted extrusion v36 replay");
            Check(WriteSurface(*tapered->surface_, path / "tapered.step"), "export drafted extrusion");
            auto stepTaper = LoadModel(path / "tapered.step").exact_;
            Check(stepTaper && stepTaper->surface_->pieces_.size() == 2 &&
                      std::abs(stepTaper->surface_->pieces_[1].volume_ - volume) < 1.e-6,
                  "drafted extrusion STEP replay");
            auto wall = taper;
            wall.extrude_draft_ = 0.;
            wall.extrude_wall_ = -2.;
            wall.secondary_ = 2.;
            auto tube = EditSurface(*start->surface_, wall);
            Check(bool(tube), "two-sided wall fixture");
            periodic[10].cage_ = tube->cage_;
            periodic[10].version_ = tube;
            Check(SaveProject(periodic, path / "tube.sr3d"), "save tube");
            auto loadedTube = LoadProject(path / "tube.sr3d");
            Check(loadedTube && loadedTube->at(10).version_->surface_->history_.back() == wall &&
                      std::abs(loadedTube->at(10).version_->surface_->pieces_[1].volume_ - 2128.) < 1.e-6,
                  "v37 tube replay");
            Check(WriteSurface(*tube->surface_, path / "tube.step"), "export tube");
            auto stepTube = LoadModel(path / "tube.step").exact_;
            Check(stepTube && stepTube->surface_->pieces_.size() == 2 &&
                      std::abs(stepTube->surface_->pieces_[1].volume_ - 2128.) < 1.e-6,
                  "STEP tube replay");
            SurfaceOperation adjacent{Tool::EXTRUDE, Domain::FACE, 0, {}, 2, 8.};
            const auto& planes = start->surface_->pieces_[0].planes_;
            for (uint32_t i = 0; i < planes.size(); ++i)
                if (planes[i] && (planes[i]->normal_.y < -.99 || planes[i]->normal_.z > .99))
                    adjacent.ids_.push_back(i);
            auto joined = ExtrudeRegions(*start->surface_, adjacent, {ExtrudeMode::UNION, {0}, false, true});
            Check(bool(joined), "individual joined fixture");
            periodic[10].cage_ = joined->cage_;
            periodic[10].version_ = joined;
            Check(SaveProject(periodic, path / "corner.sr3d"), "save joined corner");
            auto cornerProject = LoadProject(path / "corner.sr3d");
            Check(cornerProject && cornerProject->at(10).version_->surface_->history_ ==
                      joined->surface_->history_, "replay both direction vectors and unions");
            Check(WriteSurface(*joined->surface_, path / "corner.step"), "export joined corner");
            auto cornerStep = LoadModel(path / "corner.step").exact_;
            Check(cornerStep && cornerStep->surface_->pieces_.size() == 1 &&
                      std::abs(cornerStep->surface_->pieces_[0].volume_ - 64000. -
                               12800. * std::sqrt(2.)) < 1.e-5, "joined corner STEP volume");
            periodic[10].cage_ = conicRound->cage_;
            periodic[10].version_ = conicRound;
            Check(SaveProject(periodic, path / "conic.sr3d"), "save two-distance fillet");
            auto conicProject = LoadProject(path / "conic.sr3d");
            Check(conicProject && conicProject->at(10).version_->surface_->history_ ==
                      conicRound->surface_->history_ &&
                      std::abs(conicProject->at(10).version_->surface_->pieces_[0].volume_ -
                               conicRound->surface_->pieces_[0].volume_) < 1.e-5,
                  "conic fillet v34 replay");
            for (auto pair : {glm::dvec2(5., .001), glm::dvec2(.001, 5.)}) {
                SurfaceOperation tiny{Tool::CONIC, Domain::EDGE, 0, {0}, 2, pair.x, pair.y};
                auto precise = EditSurface(*start->surface_, tiny);
                Check(bool(precise), "SOLID-003 exact dimensions");
                periodic[10].cage_ = precise->cage_;
                periodic[10].version_ = precise;
                Check(SaveProject(periodic, path / "tiny.sr3d"), "save extreme ratio");
                auto project = LoadProject(path / "tiny.sr3d");
                Check(project && project->size() > 10 && project->at(10).version_ &&
                          project->at(10).version_->surface_, "load extreme ratio");
                const auto& restored = *project->at(10).version_->surface_;
                Check(restored.history_.size() == 1 && restored.history_.front() == tiny &&
                          restored.pieces_.size() == 1 &&
                          std::abs(restored.pieces_[0].volume_ - 63999.957079633) < 1.e-5 &&
                          std::get<CAD::Body>(restored.exact_->shapes_[0]).Shell().IsClosedManifold(),
                      "SOLID-003 preserve 0.001 mm and side order after project reload");
            }
            periodic[10].cage_ = pickedCut->cage_;
            periodic[10].version_ = pickedCut;
            Check(SaveProject(periodic, path / "cut.sr3d"), "save picked cut");
            auto cuts = LoadProject(path / "cut.sr3d");
            Check(cuts && cuts->at(10).version_->surface_->history_ == pickedCut->surface_->history_ &&
                      cuts->at(10).version_->surface_->pieces_.size() == 4, "v32 cut replay");
            periodic[10].cage_ = circular->cage_;
            periodic[10].version_ = circular;
            Check(SaveProject(periodic, path / "arc.sr3d"), "save circular operations");
            auto arcs = LoadProject(path / "arc.sr3d");
            Check(arcs && arcs->at(10).version_->surface_->history_ == circular->surface_->history_ &&
                      arcs->at(10).version_->surface_->curves_ == circular->surface_->curves_ &&
                      arcs->at(10).version_->surface_->Regions().size() == 1,
                  "v31 arc and sector project replay");
        }
        Check(SaveProject(project, path / "shape.sr3d"), "save");
        auto restored = LoadProject(path / "shape.sr3d");
        Check(
            restored && restored->size() == 12 &&
                restored->at(10).version_->surface_->history_ == modes->surface_->history_ &&
                restored->at(10).version_->surface_->curves_ == modes->surface_->curves_ &&
                restored->at(8).version_->surface_->history_ == smooth->surface_->history_ &&
                restored->at(8).version_->surface_->curves_ == smooth->surface_->curves_ &&
                restored->at(9).version_->surface_->curves_ == bridge->surface_->curves_ &&
                restored->at(7).version_->surface_->history_ == plate->surface_->history_ &&
                restored->at(7).version_->surface_->curves_ == plate->surface_->curves_ &&
                restored->at(7).version_->surface_->pieces_.size() == 2 &&
                restored->at(5).version_->surface_->curves_.size() == 3 &&
                restored->at(6).version_->surface_->history_ == grid->surface_->history_ &&
                restored->at(3).version_->surface_->history_ == drilled->surface_->history_ &&
                restored->at(4).version_->surface_->history_ == hex->surface_->history_ &&
                restored->at(2).version_->surface_->pieces_.size() == 7 &&
                restored->back().cage_->points_.size() == 3 &&
                restored->front().version_->surface_ &&
                restored->at(1).version_->surface_->history_ == raised->surface_->history_,
            "restore");
        Check(
            bool(EditSurface(
                *restored->at(1).version_->surface_, {Tool::MOVE, Domain::POINT, 0, {4}, 2, -1.})),
            "re-edit");
        std::filesystem::remove_all(path);
        std::cout << "CAD tests passed\n";
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        std::error_code cleanup;
        std::filesystem::remove_all(path, cleanup);
        if (cleanup) std::cerr << "Cannot clean " << path << " (" << cleanup.message() << ")\n";
        return 1;
    }
}
