/**
 * @file channel-tests.cc
 * @brief Check native channel editing independently of window rendering.
 */
#include "app/sr3d/model/sculpt-channels.h"
#include "app/sr3d/model/sculpt-dial.h"
#include "app/sr3d/model/sculpt-matcap.h"
#include <glm/ext/matrix_clip_space.hpp>
#include "components/nerion/scene/texture.h"
#include "app/sr3d/model/sculpt-levels.h"
#include "app/sr3d/model/project-part.h"
#include <chrono>
#include <future>
#include <thread>
#include "app/sr3d/components/act/aio/stroke-queue.h"
#include "app/sr3d/model/sculpt-cache.h"
#include "app/sr3d/model/sculpt-tiles.h"
#include "app/sr3d/model/topology.h"
#include "sculpter/sculpter.h"
#include "sculpter/stroke/filter.h"
#include "surface/mesh.h"
#include "app/sr3d/components/module/dashboard/brush-guides.h"
#include <bit>
#include <cmath>
#include <iostream>
#include <numbers>
#include <stdexcept>

namespace {
using namespace XOS::Sr3d::Detail;
namespace S           = XOS::TS::Surface;
namespace Engine      = XOS::TS::Sculpter;
using Status          = Engine::ChannelStatus;
using Edit            = ChannelEdit;
constexpr auto kMask  = "v:sculpt:mask";
constexpr auto kColor = "v:topo:color";
constexpr auto kGroup = "f:sculpt:set";

void Check(bool valid, const char* name) {
    if (!valid) {
        throw std::runtime_error(name);
    }
}

/** @brief A known one-ring neighborhood with a center hit and an untouched boundary. */
std::shared_ptr<Cage> Grid() {
    auto mesh = std::make_shared<Cage>();
    for (int y = -10; y <= 10; ++y) {
        for (int x = -10; x <= 10; ++x) {
            uint32_t a = mesh->points_.size();
            mesh->points_.emplace_back(x, y, 0);
            if (x < 10 && y < 10) {
                mesh->corners_.insert(mesh->corners_.end(), {a, a + 1, a + 22, a + 21});
                mesh->offsets_.push_back(mesh->corners_.size());
            }
        }
    }
    return mesh;
}

SculptResult Stamp(SculptSettings settings, float pressure = 1) {
    return Sculpt(
        Grid(),
        {},
        settings,
        [pressure, first = true]() mutable -> std::optional<SculptRay> {
            if (!first) {
                return {};
            }
            first = false;
            return SculptRay{
                {0, 0, 50},
                {0, 0, -1},
                {6, 0,  0},
                false, pressure
            };
        },
        {},
        {});
}

float Weight(const SculptResult& mesh, uint32_t v) {
    Check(HasLayer(mesh, SculptLayer::MASK), "Missing mask");
    return mesh->sculpt_->GetVertexProperty<float>(kMask)[S::Vertex(v)];
}

glm::vec3 Color(const SculptResult& mesh, uint32_t v) {
    Check(HasLayer(mesh, SculptLayer::COLOR), "Missing paint");
    return mesh->sculpt_->GetVertexProperty<glm::vec3>(kColor)[S::Vertex(v)];
}

/** @brief Keep a stable reference for displacement brushes after masking or changing colors. */
/** @brief Replay control inputs against a real grid and the warm and cold attribute paths. */
void MaskGestures() {
    using Phase      = SculptInput::Phase;
    auto        base = EvaluateMesh(Grid(), {});
    SculptCache cache;
    Check(PrimeSculpt(base->cage_, base, cache), "Prepare mask surface");
    const SculptSettings mask{.brush_ = 37};
    MaskCamera           view;
    view.size_         = {32, 32};
    view.clip_         = glm::orthoRH_NO(-16.f, 16.f, 16.f, -16.f, -16.f, 16.f);
    const auto project = [&](const SculptResult& source,
                             MaskOutline         outline,
                             int                 axes = 0,
                             SculptCache* active      = nullptr) {
        for (auto& point : outline.points_) {
            point += glm::vec2(16);
        }
        StrokeQueue queue;
        queue.Push({.phase_ = Phase::BEGIN, .invert_ = outline.subtract_, .projected_ = true});
        queue.Push(
            {.phase_     = Phase::END,
             .projected_ = true,
             .region_    = std::make_shared<ProjectedMask>(outline, view, axes)});
        return queue.Run(source->cage_, source, mask, {}, {}, {}, active);
    };
    constexpr uint32_t center = 220;
    auto               box    = project(
        base,
        {
            MaskShape::BOX, false, {{6, 3}, {2, -3}}
    },
        1,
        &cache);
    Check(
        box && Weight(box, center + 4) == 1 && Weight(box, center - 4) == 1 &&
            Weight(box, center) == 0 && box->cage_->points_ == base->cage_->points_ &&
            !HasLayer(base, SculptLayer::MASK),
        "Projected box, mirror X and snapshot independence");
    auto removed = project(
        box,
        {
            MaskShape::ELLIPSE, true, {{2, -3}, {6, 3}}
    },
        0,
        &cache);
    Check(
        removed && Weight(removed, center + 4) == 0 && Weight(removed, center - 4) == 1 &&
            Weight(removed, center + 6 + 3 * 21) == 1 && Weight(box, center + 4) == 1,
        "Subtract ellipse");
    auto rim = EditChannel(box->cage_, box, Edit::BOUNDARY_MASK, {});
    Check(
        rim && Weight(rim, 0) == 1 && Weight(rim, 10) == 1 && Weight(rim, center) == 0 &&
            Weight(rim, center + 4) == 1 && Weight(box, 0) == 0,
        "Open rim mask must preserve existing weights");
    Check(
        EditChannel(rim->cage_, rim, Edit::BOUNDARY_MASK, {}) == rim,
        "Duplicate rim created history");
    auto groups = EditChannel(box->cage_, box, Edit::MASK_TO_GROUP, {.group_ = 3});
    Check(
        groups && HasLayer(groups, SculptLayer::GROUP) && !HasLayer(box, SculptLayer::GROUP) &&
            Weight(groups, center + 4) == 1,
        "Mask to group changed the source");
    const auto ids = groups->sculpt_->GetFaceProperty<int>("f:sculpt:set");
    Check(ids[S::Face(0)] == 0 && ids[S::Face(214)] == 3, "Face group did not match masked region");
    auto stripped = EditChannel(groups->cage_, groups, Edit::CLEAR_MASK, {});
    auto recalled = EditChannel(stripped->cage_, stripped, Edit::GROUP_MASK, {.group_ = 3});
    Check(
        recalled && Weight(recalled, center + 4) == 1 && Weight(recalled, center) == 0,
        "Cannot recall a mask from a saved face group");
    auto lasso = project(
        base,
        {
            MaskShape::LASSO, false, {{-6, -6}, {6, -6}, {6, 6}, {0, 0}, {-6, 6}}
    });
    Check(
        lasso && Weight(lasso, center - 21) == 1 && Weight(lasso, center + 21) == 0 &&
            Weight(lasso, center + 4 + 21) == 1,
        "Concave lasso");
    Check(
        project(
            box,
            {
                MaskShape::BOX, false, {{1, 2}, {2, 3}}
    }) == box &&
            project(box, {MaskShape::LASSO, false, {{1, 2}, {2, 3}}}) == box,
        "Tiny contour committed");
    auto       sheets = Grid();
    const auto sheet  = Grid();
    for (auto p : sheet->points_) {
        p.z = -2;
        sheets->points_.push_back(p);
    }
    for (auto index : sheet->corners_) {
        sheets->corners_.push_back(index + 441);
    }
    for (size_t i = 1; i < sheet->offsets_.size(); ++i) {
        sheets->offsets_.push_back(sheet->offsets_[i] + sheet->corners_.size());
    }
    auto              pair = EvaluateMesh(sheets, {});
    const MaskOutline overlap{
        MaskShape::BOX, false, {{-4, -4}, {4, 4}}
    };
    auto both = project(pair, overlap);
    Check(both && Weight(both, center) == 1 && Weight(both, center + 441) == 1, "Through mask");
    view.through_ = false;
    auto front    = project(pair, overlap);
    Check(
        front && Weight(front, center) == 1 && Weight(front, center + 441) == 0,
        "Hidden surface protected");
    const auto checkIndexed = [&] {
        SculptCache warmed;
        Check(PrimeSculpt(pair->cage_, pair, warmed), "Prepare two sheets");
        const auto reference = project(pair, overlap);
        const auto indexed   = project(pair, overlap, 0, &warmed);
        Check(indexed && reference && indexed != pair, "Indexed mask rejected");
        for (int vertex = 0; vertex < 882; ++vertex) {
            Check(
                Weight(reference, vertex) == Weight(indexed, vertex),
                "Cached and uncached occlusion diverged");
        }
    };
    checkIndexed();
    const auto orthographic = view.clip_;
    view.clip_              = glm::frustumRH_NO(-1.f, 1.f, -1.f, 1.f, 1.f, 100.f);
    view.clip_[3] -= view.clip_[2] * 18.f;
    checkIndexed();
    view.clip_    = orthographic;
    view.through_ = true;
    view.clip_    = glm::frustumRH_NO(-1.f, 1.f, -1.f, 1.f, 1.f, 100.f);
    ProjectedMask lens(
        {
            MaskShape::BOX, false, {{12, 12}, {20, 20}}
    },
        view,
        0);
    Check(
        lens.Contains({2, 0, -10}) && !lens.Contains({2, 0, -3}) && !lens.Contains({0, 0, 5}),
        "Perspective and near clipping");
    const auto blank = [&](float travel, bool smooth = false, bool crossing = false) {
        StrokeQueue     queue;
        const SculptRay miss{
            {40, 30, 15},
            { 0,  0, -1},
            { 4,  0,  0}
        };
        queue.Push({Phase::BEGIN, miss, smooth});
        if (crossing) {
            queue.Push({
                Phase::MOVE, {{0, 0, 15}, {0, 0, -1}, {4, 0, 0}},
                 false, false, {20, 0}
            });
        }
        queue.Push({
            Phase::END, miss, smooth, false, {travel, 0}
        });
        return queue.Run(box->cage_, box, mask, {}, {}, {}, nullptr);
    };
    auto inverted = blank(1);
    Check(
        inverted && Weight(inverted, center) == 1 && Weight(inverted, center + 4) == 0,
        "Background tap");
    Check(
        blank(7) == box && blank(1, true) == box && blank(24, false, true) == box,
        "Background jitter or smoothing altered mask");
    auto clear = blank(24);
    Check(
        clear && !HasLayer(clear, SculptLayer::MASK) && Weight(box, center + 4) == 1,
        "Background drag");
    std::shared_ptr<S::Mesh> next;
    Check(
        Engine::EditChannel(*box->sculpt_, next, Edit::MASK_REGION) == Status::INVALID && !next,
        "Missing region predicate");
    std::stop_source stop;
    auto             interrupted = Engine::EditChannel(
        *box->sculpt_,
        next,
        Edit::MASK_REGION,
        Engine::MaskMode::PROTECT,
        glm::vec3(1),
        1,
        stop.get_token(),
        [&](glm::dvec3) {
            stop.request_stop();
            return true;
        });
    Check(
        interrupted == Status::CANCELLED && !next && Weight(box, center) == 0, "Mask cancellation");
    const auto root = std::filesystem::path(__FILE__).parent_path().parent_path().parent_path() /
                      "app/sr3d/assets/matcap";
    for (auto name : kMatcaps) {
        const auto image = XOS::Nerion::Texture::Load(root / (std::string(name) + ".png"));
        Check(
            image && image->GetImage().pixels_.size() == 512 * 512 * 4 &&
                image->ColorSpace() == XOS::Nerion::TextureColorSpace::SRGB,
            "Missing MatCap");
    }
    std::cout
        << "Mask gestures, projection, cancellation and six Nerion material captures passed\n";
}

void Displacement() {
    SculptCache cache;
    auto        stroke =
        [&](std::shared_ptr<const Cage> grid, SculptResult previous, int id, float detail = 0) {
            return Sculpt(
                grid,
                previous,
                {.brush_ = id, .strength_ = 25, .detail_ = detail},
                [first = true]() mutable -> std::optional<SculptRay> {
                    if (!first) {
                        return {};
                    }
                    first = false;
                    return SculptRay{
                        {0, 0, 50},
                        {0, 0, -1},
                        {6, 0,  0}
                    };
                },
                {},
                {},
                &cache);
        };
    auto grid = Grid();
    auto draw = stroke(grid, {}, 6);
    Check(draw && cache.Matches(draw->cage_, draw), "Small-mesh index not retained");
    auto query   = FreezeProbe(cache);
    auto painted = EditChannel(draw->cage_, draw, Edit::FILL_COLOR, {}, {}, &cache);
    Check(painted && cache.Matches(painted->cage_, painted), "Fill lost session");
    auto erase = stroke(painted->cage_, painted, 24);
    Check(
        erase && erase->cage_->points_[220].z < draw->cage_->points_[220].z,
        "Erase lost rest position");
    auto hit = query(SculptRay{
        {0, 0, 50},
        {0, 0, -1},
        {6, 0,  0}
    });
    Check(
        hit && std::abs(hit->z - draw->cage_->points_[220].z) < 1e-5,
        "Frozen query changed after deformation");
    auto denser = stroke(grid, {}, 17, .6f);
    Check(
        denser && denser->cage_->points_.size() > grid->points_.size(),
        "Density ignored target edge");
}

/** @brief Replaying a line at a higher tablet rate must not pile up extra clay or mask. */
SculptResult Stroke(const SculptResult& source, int brush, int samples, float radius = 2.f) {
    return Sculpt(
        source->cage_,
        source,
        {.brush_ = brush, .strength_ = 35, .spacing_ = 20},
        [=, i = 0]() mutable -> std::optional<SculptRay> {
            if (i > samples) {
                return {};
            }
            double x = samples ? -2. + 4. * i / samples : 0.;
            ++i;
            return SculptRay{
                {     x, 0, 50},
                {     0, 0, -1},
                {radius, 0,  0},
                false, 1.f
            };
        },
        {},
        {});
}

/** @brief Replay the actual window queue, including idle previews, modifier changes and
 * cancellation. */
void ContactFlow() {
    using Phase = SculptInput::Phase;
    using namespace std::chrono_literals;
    auto       base = EvaluateMesh(Grid(), {});
    const auto contact =
        [](Phase phase, double x, double y, bool smooth = false, bool inverse = false) {
            return SculptInput{
                phase, {{x, y, 50}, {0, 0, -1}, {2, 0, 0}, false, 1.f},
                 smooth, inverse
            };
        };
    const SculptSettings draw{.brush_ = 6, .strength_ = 35, .spacing_ = 20};
    const SculptSettings smooth{.brush_ = 0, .strength_ = 70, .spacing_ = 10};
    const auto           run = [&](StrokeQueue& queue) {
        return queue.Run(base->cage_, base, draw, smooth, {}, {}, nullptr);
    };
    const auto same = [](const SculptResult& a, const SculptResult& b) {
        /*
         * Dense previews retain the original cage. Compare the displayed
         * coordinates so a stale tile cannot pass as a successful rollback.
         */
        if (!a || !b) {
            return false;
        }
        const auto first  = ResolveCage(*a);
        const auto second = ResolveCage(*b);
        if (!first || !second || first->points_.size() != second->points_.size()) {
            return false;
        }
        for (size_t i = 0; i < first->points_.size(); ++i) {
            if (!(glm::distance(first->points_[i], second->points_[i]) < 1.e-5)) {
                return false;
            }
        }
        return true;
    };
    // Absolute previews can be coalesced. An anchored return to the origin
    // cancels the deformation, even with a full input queue at release.
    for (const int id : {3, 35}) {
        const auto handle = [&](int count, double end) {
            StrokeQueue path;
            path.Push(contact(Phase::BEGIN, 0, 0));
            for (int i = 1; i <= count; ++i) {
                path.Push(contact(Phase::MOVE, .5 * i / count, 0));
            }
            path.Push(contact(Phase::END, end, 0));
            return path.Run(base->cage_, base, {.brush_ = id}, smooth, {}, {}, nullptr);
        };
        const auto dragged = handle(256, .5);
        Check(!same(dragged, base) && same(dragged, handle(0, .5)), "Absolute preview lag");
        Check(same(handle(256, 0.), base), "Absolute handle did not return to its anchor");
    }
    // No spin inside the threshold, on radial drags, or after exact reversal.
    SculptDial dial;
    constexpr double pi = std::numbers::pi;
    Check(dial.Move(3., 4., 5.) == 0. && !dial.Start(), "Twist jitter at the pivot");
    for (int i = 0; i <= 16; ++i) {
        const double a = pi * i / 4.;
        Check(std::abs(dial.Move(8 * std::cos(a), 8 * std::sin(a), 5.) - a) < 1.e-9,
              "Twist jumped at the angular seam");
    }
    Check(std::abs(dial.Move(1., 1., 5.) - 4 * pi) < 1.e-9, "Twist lost turns at the pivot");
    const auto spin = [&](double dy, bool reverse, bool captured) {
        StrokeQueue path;
        SculptDial  input;
        const auto step = [&](Phase phase, double x, double y) {
            auto sample = contact(phase, x, y);
            sample.ray_.pixels_ = 64.f;
            if (captured) {
                sample.ray_.twist_ = input.Move(x * 32., y * 32., 5.);
            }
            path.Push(sample);
        };
        step(Phase::BEGIN, 0., 0.);
        step(Phase::MOVE, 0., .05);
        step(Phase::MOVE, .25, 0.);
        step(Phase::MOVE, .5, dy);
        step(Phase::END, .5, reverse ? 0. : dy);
        return path.Run(base->cage_, base, {.brush_ = 36}, smooth, {}, {}, nullptr);
    };
    const auto spun = spin(.5, false, false);
    Check(same(base, spin(0., false, false)), "Radial drag unexpectedly twisted the mesh");
    Check(same(base, spin(.5, true, false)), "Reversed twist left a persistent deformation");
    Check(spun && spun->cage_->points_[221].y > 0 && same(spun, spin(.5, false, true)),
          "Twist direction or preview coalescing");
    const auto ramp = [&](int count, double begin, double end) {
        return Sculpt(
            base->cage_, base,
            {.brush_ = 6, .strength_ = 30, .spacing_ = 20, .pressure_radius_ = true},
            [=, i = 0]() mutable -> std::optional<SculptRay> {
                if (i > count) {
                    return {};
                }
                const double f = double(i++) / count;
                return SculptRay{
                    {-2. + 4. * f, 0., 50.}, {0, 0, -1}, {2, 0, 0}, false,
                    float(std::lerp(begin, end, f)), 72.f};
            },
            {}, {});
    };
    Check(same(ramp(1, .25, 1.), ramp(128, .25, 1.)), "Rising pressure changed sample positions");
    Check(same(ramp(1, 1., .25), ramp(128, 1., .25)), "Falling pressure changed sample positions");
    const auto release = [&](double x) {
        StrokeQueue path;
        path.Push(contact(Phase::BEGIN, 0., 0.));
        path.Push(contact(Phase::END, x, 0.));
        return run(path);
    };
    Check(same(release(0.), release(.32)), "A partial interval left a heavy release spot");
    Check(!same(release(0.), release(.4)), "The last complete interval was dropped");

    /*
     * A fast segment and the same path at tablet rate must land at the
     * same point. Verify the old dead zone, a stationary pen and a reversal.
     */
    XOS::TS::Sculpter::StrokeFilter filter;
    filter.Reset({0., 0.});
    const auto tiny = filter.Move({1., 0.}, 20.);
    Check(tiny.x >= .25 && tiny.x < 1., "Small sculpt input was suppressed");
    Check(filter.Move({1., 0.}, 20.) == tiny, "Stationary nib drifted");
    filter.Reset({0., 0.});
    const auto single = filter.Move({60., 80.}, 20.);
    filter.Reset({0., 0.});
    glm::dvec2 many{};
    for (int i = 1; i <= 200; ++i) {
        many = filter.Move({i * .3, i * .4}, 20.);
    }
    Check(glm::distance(many, single) < 1.e-9, "Filter depends on input rate");
    Check(glm::distance(many, glm::dvec2(60., 80.)) <= 20., "Filter exceeded lag budget");
    Check(filter.Move({0., 0.}, 20.).x < many.x, "Reversing was ignored");
    Check(filter.Move({1., 2.}, 0.) == glm::dvec2(1., 2.), "Unfiltered pen was delayed");
    filter.Reset({97., 42.});
    Check(filter.Move({97., 42.}, 15.) == glm::dvec2(97., 42.), "Stale stroke carried over");

    /*
     * A pressure apex must survive a backlog even on a straight line.
     * Both sides of the peak interpolate exactly on binary subdivisions.
     */
    const auto pulse = [&](int steps) {
        StrokeQueue path;
        for (int i = 0; i <= 2 * steps; ++i) {
            const double t = double(i - steps) / steps;
            const auto phase = !i ? Phase::BEGIN : i == 2 * steps ? Phase::END : Phase::MOVE;
            auto sample = contact(phase, 4. * t, 0.);
            sample.ray_.pressure_ = float(1. - .75 * std::abs(t));
            path.Push(sample);
        }
        return run(path);
    };
    Check(same(pulse(1), pulse(256)), "Pressure peak changed when the queue filled");

    StrokeQueue shortLine;
    shortLine.Push(contact(Phase::BEGIN, -2, 0));
    shortLine.Push(contact(Phase::END, 2, 0, true, true));
    Check(
        shortLine.Closed() && same(run(shortLine), Stroke(base, 6, 1)),
        "Modifier release lost the last span or stamped a second brush");
    StrokeQueue livePen;
    livePen.Push(contact(Phase::BEGIN, -2, 0));
    Check(!livePen.AfterRelease(Command::BRUSH, 2), "Open stroke changed tools");
    Check(!shortLine.AfterRelease(Command::DELETE_SELECTED, 0), "Queued a destructive command");
    Check(shortLine.AfterRelease(Command::DOCUMENT_HISTORY, 0) &&
              shortLine.AfterRelease(Command::DOCUMENT_HISTORY, 1) &&
              shortLine.AfterRelease(Command::BRUSH, 7) &&
              shortLine.AfterRelease(Command::BRUSH_RADIUS, 32),
          "Lost rapid actions after pen-up");
    const std::vector<std::pair<Command, int>> expected{
        {Command::DOCUMENT_HISTORY, 0}, {Command::DOCUMENT_HISTORY, 1},
        {Command::BRUSH, 7}, {Command::BRUSH_RADIUS, 32}};
    Check(shortLine.Actions() == expected, "Changed the order of actions between strokes");

    const auto replay = [&](int rate) {
        StrokeQueue path;
        path.Push(contact(Phase::BEGIN, -4, -4));
        for (int step = 1; step <= rate; ++step) {
            path.Push(contact(Phase::MOVE, -4. + 8. * step / rate, -4));
        }
        for (int step = 1; step <= rate; ++step) {
            path.Push(contact(Phase::MOVE, 4, -4. + 8. * step / rate, true));
        }
        for (int step = 1; step <= rate; ++step) {
            path.Push(contact(Phase::MOVE, 4. - 8. * step / rate, 4, false, true));
        }
        path.Push(contact(Phase::END, -4, 4));
        return run(path);
    };
    const auto corners = replay(1);
    Check(
        corners && corners->cage_->points_[136].z > 0 && corners->cage_->points_[304].z < 0,
        "Temporary smooth did not restore the original brush or invert");
    Check(same(corners, replay(256)), "Input burst dropped a turn or modifier boundary");

    StrokeQueue live;
    live.Push(contact(Phase::BEGIN, -2, 0));
    std::promise<void> started, paused;
    auto               initial = started.get_future();
    auto               idle    = paused.get_future();
    SculptResult       last;
    std::jthread       worker([&](std::stop_token stop) {
        int count = 0;
        last      = live.Run(
            base->cage_,
            base,
            draw,
            smooth,
            [&](SculptResult frame) {
                live.Stage(std::move(frame));
                if (++count == 1) {
                    started.set_value();
                } else if (count == 2) {
                    paused.set_value();
                }
            },
            stop,
            nullptr);
    });
    Check(initial.wait_for(2s) == std::future_status::ready, "Missing initial preview");
    live.Push(contact(Phase::MOVE, 2, 0));
    Check(idle.wait_for(2s) == std::future_status::ready, "Paused stroke required another input");
    auto latest = live.Take();
    Check(!live.Take() && same(latest, Stroke(base, 6, 1)), "Stale frame backlog");
    live.Push(contact(Phase::END, 2, 0));
    worker.join();
    Check(last == latest, "Pen-up rebuilt an unchanged display");
    StrokeQueue zero;
    zero.Push(contact(Phase::BEGIN, 0, 0));
    zero.Push(contact(Phase::END, 1, 0));
    Check(
        zero.Run(base->cage_, base, {.strength_ = 0}, smooth, {}, {}, nullptr) == base,
        "Zero strength stroke stalled or altered the mesh");

    /*
     * A cancelled preview must release its warmed session to the next gesture.
     * A different document version must never qualify for that same session.
     */
    SculptCache warm;
    Check(PrimeSculpt(base->cage_, base, warm), "Prepare cancellable contact");
    const auto  session  = warm.session_;
    const auto  baseline = warm.baseline_;
    StrokeQueue cancel;
    cancel.Push(contact(Phase::BEGIN, 0, 0));
    std::stop_source interrupt;
    const auto       aborted = cancel.Run(
        base->cage_,
        base,
        draw,
        smooth,
        [&](SculptResult) { interrupt.request_stop(); },
        interrupt.get_token(),
        &warm);
    Check(!aborted && base->cage_->points_[220].z == 0, "Cancellation published a partial edit");
    Check(
        interrupt.stop_requested() && warm.Matches(base->cage_, base) &&
            !warm.Matches(base->cage_, corners) && warm.session_ == session &&
            warm.baseline_ == baseline,
        "Rollback lost the prepared version or accepted a different revision");

    /*
     * Replay after cancellation against an independent cold stroke, including
     * every point along the path. No displacement may survive the abandoned dab.
     */
    StrokeQueue resume;
    resume.Push(contact(Phase::BEGIN, -2, 0));
    resume.Push(contact(Phase::END, 2, 0));
    const auto resumed = resume.Run(base->cage_, base, draw, smooth, {}, {}, &warm);
    Check(
        warm.session_ == session && same(resumed, latest) && !same(resumed, base),
        "First contact after rollback rebuilt the session or retained a cancelled dab");
    std::cout << "Contact flow passed: idle preview, release, Shift, inversion, 768 moves, queue, "
                 "cancellation\n";
}

/** @brief Verify deterministic sampling, level round trips and atomic file restoration. */
void LevelsAndSpacing() {
    auto base = EvaluateMesh(Grid(), {});
    Check(bool(base), "No control grid");
    for (int brush : {6, 7, 8, 9, 10, 37}) {
        auto sparse = Stroke(base, brush, 1);
        auto dense  = Stroke(base, brush, 128);
        Check(sparse && dense && sparse != base && dense != base, "Empty sampled stroke");
        for (size_t i = 0; i < sparse->cage_->points_.size(); ++i) {
            if (glm::distance(sparse->cage_->points_[i], dense->cage_->points_[i]) >= 1.e-5) {
                std::cerr << "Brush " << brush << " vertex " << i << " z "
                          << sparse->cage_->points_[i].z << " vs " << dense->cage_->points_[i].z
                          << std::endl;
                throw std::runtime_error("Pointer event rate changed geometry");
            }
            if (brush == 37) {
                Check(
                    std::abs(Weight(sparse, i) - Weight(dense, i)) < 1.e-5,
                    "Pressure sample drift");
            }
        }
    }
    auto pending = base;
    for (int i = 0; i < 3; ++i) {
        auto next = Stroke(pending, 12, 0);
        Check(next && next != pending, "Repeated layer did not advance");
        pending = next;
    }
    Check(
        pending->cage_->points_[220].z > 0.f && base->cage_->points_[220].z == 0.f,
        "Accumulated layer altered the input");
    Check(
        !ChangeSculptLevel(base->cage_, base, SculptLevels::kMaximum + 1),
        "Out-of-range level was accepted");
    auto high = ChangeSculptLevel(base->cage_, base, 1);
    Check(
        high && high->levels_ && high->cage_->points_.size() > base->cage_->points_.size(),
        "Level one failed");
    auto fine = Stroke(high, 6, 0);
    Check(fine && fine != high && fine->levels_ == high->levels_, "Lost subdivision on stroke");
    auto low = ChangeSculptLevel(fine->cage_, fine, 0);
    Check(low && low->cage_->points_ == base->cage_->points_, "Lost coarse cage");
    Check(!ChangeSculptLevel(low->cage_, low, -1), "Discarded higher level");
    auto back = ChangeSculptLevel(low->cage_, low, 1);
    Check(back && back->cage_->points_ == fine->cage_->points_, "Round trip lost detail");
    const auto path =
        std::filesystem::temp_directory_path() /
        ("sr3d-resolution-" +
         std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()) + ".sr3d");
    Check(
        SaveProject(
            {
                {.cage_ = low->cage_, .version_ = low}
    },
            path),
        "Cannot save levels");
    auto loaded = LoadProject(path);
    std::filesystem::resize_file(path, std::filesystem::file_size(path) - 1);
    const auto truncated = LoadProject(path);
    std::filesystem::remove(path);
    Check(loaded && loaded->size() == 1 && !truncated, "Invalid hierarchy stream");
    auto reload = ChangeSculptLevel(loaded->front().cage_, loaded->front().version_, 1);
    Check(reload && reload->cage_->points_ == fine->cage_->points_, "File lost detail");
    auto coarse = Stroke(low, 6, 0, 5);
    Check(coarse && coarse != low, "Coarse change failed");
    auto combined = ChangeSculptLevel(coarse->cage_, coarse, 1);
    Check(combined && combined->cage_->points_ != fine->cage_->points_, "Lost coarse motion");
    auto& after = *combined->levels_->reference_[1];
    for (size_t i = 0; i < after.size(); ++i) {
        auto delta = combined->cage_->points_[i] - after[i];
        Check(
            glm::distance(delta, fine->cage_->points_[i] - high->cage_->points_[i]) < 1e-5,
            "Coarse change destroyed fine relief");
    }
    const auto masked = Stroke(combined, 37, 0);
    Check(
        masked && masked->levels_ && HasLayer(masked, SculptLayer::MASK),
        "Mask stroke erased sculpt levels");
    auto filtered = EditChannel(masked->cage_, masked, Edit::GROW, {});
    Check(
        filtered && filtered != masked && filtered->levels_ == masked->levels_,
        "Mask filter erased sculpt levels");
    auto second = ChangeSculptLevel(filtered->cage_, filtered, 2);
    Check(
        second && second->levels_->highest_ == 2 && HasLayer(second, SculptLayer::MASK),
        "Mask did not interpolate to a new level");
    auto first = ChangeSculptLevel(second->cage_, second, 0);
    Check(first && first->levels_->highest_ == 2, "Cannot return to base");
    auto next = ChangeSculptLevel(first->cage_, first, 2);
    Check(
        next && next->cage_->points_ == second->cage_->points_ && HasLayer(next, SculptLayer::MASK),
        "Second level lost correspondence");
    auto erased = Stroke(fine, 24, 0);
    Check(
        erased && erased != fine && erased->levels_ &&
            erased->cage_->points_ != fine->cage_->points_,
        "Rest shape not available for erasing");
    auto baked = ChangeSculptLevel(combined->cage_, combined, -1);
    Check(
        baked && !baked->levels_ && baked->cage_ == combined->cage_ && combined->levels_,
        "Apply mutated undo version");
    Check(Stroke(combined, 17, 1) == combined, "Dynamic topology destroyed levels");
    std::stop_source stop;
    stop.request_stop();
    Check(!ChangeSculptLevel(fine->cage_, fine, 2, stop.get_token()), "Published cancelled level");
}

void Transactions(const SculptResult& base) {
    auto            target = base->sculpt_->MakeSnapshot();
    Engine::Session session(target);
    Check(session.ApplyChannel(Edit::INVERT_MASK) == Status::EDITED, "Session inversion");
    Check(session.UndoCount() == 1 && session.Undo() && session.Redo(), "Channel undo redo");
    Check(session.ClearMask() && !target->HasVertexProperty(kMask), "Session mask clear");
    Check(!session.ClearMask() && session.UndoCount() == 2, "No-op consumed history");
    Check(session.Undo() && target->HasVertexProperty(kMask), "Undo clear");
    std::stop_source cancelled;
    cancelled.request_stop();
    Check(
        session.ApplyChannel(Edit::GROW, {}, 1, cancelled.get_token()) == Status::CANCELLED,
        "No cancellation");
    Check(session.ApplyChannel(Edit::FILL_COLOR, {-1, 0, 0}) == Status::INVALID, "Invalid color");
    Check(session.ApplyChannel(Edit::GROUP_MASK, {}, 0) == Status::INVALID, "Invalid group");
    Check(
        session.RedoCount() == 1 && session.UndoCount() == 1 && session.Redo(),
        "Failure destroyed redo");
    auto invalid = base->sculpt_->MakeSnapshot();
    static_cast<void>(invalid->AddVertexProperty<float>(kColor, 0.f));
    auto previous = target;
    Check(
        Engine::EditChannel(*invalid, target, Edit::FILL_COLOR) == Status::INVALID &&
            target == previous,
        "Bad column modified destination");
}
}

/** @brief Verify pressure, editable groups, mask neighborhoods, colors and live subdivision. */
void CheckSculptChannels() {
    LevelsAndSpacing();
    ContactFlow();
    MaskGestures();
    // Light clay pressure smooths a ridge even when the central deposit is shallow.
    auto ridge            = Grid();
    ridge->points_[220].z = .25f;
    const auto clay       = [&](float pressure) {
        return Sculpt(
            ridge,
            {},
            {.brush_ = 7},
            [pressure, first = true]() mutable -> std::optional<SculptRay> {
                if (!first) {
                    return {};
                }
                first = false;
                return SculptRay{
                          {0, 0, 10},
                          {0, 0, -1},
                          {4, 0,  0},
                          false, pressure
                };
            },
            {},
            {});
    };
    auto light = clay(.5f), full = clay(1.f);
    Check(
        light && full && light->cage_->points_[220].z < .25f &&
            full->cage_->points_[220].z > .25f && ridge->points_[220].z == .25f,
        "Inverse pressure clay finish missing");
    const auto project = [](glm::dvec3 p) {
        return glm::vec3(100 + 10 * p.x + 4 * p.z, 120 + 12 * p.y + 6 * p.z, 10 + p.z);
    };
    for (int i = 0; i < 8; ++i) {
        auto guides = BrushGuides::Reflect(i, {2, 3, 1}, 20, false, project);
        Check(
            guides.count_ == size_t((1 << std::popcount(unsigned(i))) - 1),
            "Mirror combination count");
        for (size_t j = 0; j < guides.count_; ++j) {
            Check(guides.circles_[j].z == 20, "Orthographic guide changed radius");
        }
    }
    Check(BrushGuides::Reflect(7, {0, 0, 0}, 20, true, project).count_ == 0, "Overlapping guides");
    const auto perspective = BrushGuides::Reflect(4, {2, 3, 1}, 20, true, project);
    Check(std::abs(perspective.circles_[0].z - 20.f * 11 / 9) < 1.e-4, "Perspective mirror radius");
    constexpr int  center = 220;
    SculptSettings options{.brush_ = 37, .strength_ = 100};
    const auto     mask = Stamp(options);
    Check(Weight(mask, center) > .99f && Weight(mask, 0) == 0, "Unexpected mask weights");
    const auto weak = Stamp(options, .25f);
    Check(std::abs(Weight(weak, center) - .25f) < .001f, "Strength pressure");
    options.pressure_strength_ = false;
    options.pressure_radius_   = true;
    const auto small           = Stamp(options, .25f);
    Check(
        Weight(small, center) > .99f && Weight(small, center + 4) == 0 &&
            Weight(mask, center + 4) > 0,
        "Radius pressure");
    const auto edit = [&](Edit action, SculptSettings settings = {}) {
        const auto result = EditChannel(mask->cage_, mask, action, settings);
        Check(
            result && result->cage_->points_ == mask->cage_->points_ &&
                result->cage_->corners_ == mask->cage_->corners_,
            "Attribute edit changed geometry");
        return result;
    };
    const auto inverse = edit(Edit::INVERT_MASK);
    const auto grow    = edit(Edit::GROW);
    const auto shrink  = edit(Edit::SHRINK);
    const auto sharpen = edit(Edit::SHARPEN);
    const auto soften  = edit(Edit::SOFTEN);
    for (uint32_t v = 0; v < 441; ++v) {
        const auto w = Weight(mask, v);
        Check(std::abs(w + Weight(inverse, v) - 1) < 1.e-6, "Inversion mismatch");
        Check(Weight(grow, v) >= w && Weight(shrink, v) <= w, "Morphology mismatch");
        Check(Weight(sharpen, v) == std::clamp(2 * w - .5f, 0.f, 1.f), "Sharpen mismatch");
    }
    Check(
        Weight(grow, center + 4) == 1.f && Weight(grow, center + 5) < 1.f,
        "Growth exceeded one ring");
    Check(
        Weight(soften, center + 3) < Weight(mask, center + 3) && Weight(shrink, center + 3) < 1,
        "Neighborhood filter");
    Check(
        !HasLayer(edit(Edit::CLEAR_MASK), SculptLayer::MASK) && Weight(mask, center) == 1,
        "Mask clear isolation");
    const auto protect = edit(Edit::FILL_COLOR, {.color_ = 0xff0000});
    const auto inside  = edit(Edit::FILL_COLOR, {.mask_ = 1, .color_ = 0x00ff00});
    const auto all     = edit(Edit::FILL_COLOR, {.mask_ = 2, .color_ = 0x0000ff});
    Check(
        Color(protect, 0) == glm::vec3(1, 0, 0) && Color(protect, center) == glm::vec3(1),
        "Protected fill");
    Check(
        Color(inside, 0) == glm::vec3(1) && Color(inside, center) == glm::vec3(0, 1, 0),
        "Inside fill");
    Check(
        Color(all, 0) == Color(all, center) && Color(all, center) == glm::vec3(0, 0, 1),
        "Ignore mask");
    const auto clear = EditChannel(all->cage_, all, Edit::CLEAR_COLOR, {});
    Check(
        !HasLayer(clear, SculptLayer::COLOR) && Weight(clear, center) == 1,
        "Clear color touched mask");
    Check(edit(Edit::CLEAR_GROUPS) == mask, "No-op replaced document");
    auto groups = Stamp({.brush_ = 38, .group_ = 5});
    Check(HasLayer(groups, SculptLayer::GROUP), "Groups not painted");
    const auto marked = EditChannel(groups->cage_, groups, Edit::GROUP_MASK, {.group_ = 5});
    Check(Weight(marked, center) == 1 && Weight(marked, 0) == 0, "Group to mask");
    Check(
        EditChannel(groups->cage_, groups, Edit::GROUP_MASK, {.group_ = 6}) == groups,
        "Missing label replaced mask");
    auto cleared = EditChannel(marked->cage_, marked, Edit::CLEAR_GROUPS, {});
    Check(
        !HasLayer(cleared, SculptLayer::GROUP) && Weight(cleared, center) == 1,
        "Group clear touched mask");
    auto paint = Stamp({.brush_ = 48, .strength_ = 100, .color_ = 0x80ff00});
    Check(std::abs(Color(paint, center).r - .21586f) < .001f, "Brush ignored linearized paint");
    auto live = EvaluateMesh(mask->cage_, {.level_ = 1});
    Check(bool(live), "Failed to subdivide");
    SculptCache liveCache;
    Check(
        PrimeSculpt(live->cage_, live, liveCache) && !liveCache.baseline_,
        "Subdivision needs a query index without triangle tiles");
    auto probe = FreezeProbe(liveCache);
    Check(
        probe && probe(SculptRay{
                           {0, 0, 10},
                           {0, 0, -1}
    })
                     .has_value(),
        "Missing live control-cage hit");
    auto result = EditChannel(live->cage_, live, Edit::GROW, {}, {}, &liveCache);
    Check(result && liveCache.Matches(result->cage_, result), "Live query invalid after mask edit");
    Check(
        result && result->level_ == 1 && HasLayer(result, SculptLayer::MASK),
        "Live subdivision lost");
    Displacement();
    Transactions(mask);
    std::cout << "Sculpt channel, pressure and transaction checks passed\n";
}
