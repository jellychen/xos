/**
 * @file sculpter-soup-test.cc
 * @brief Direct Soup interchange, fan validation, isolation and version restoration.
 */
#include "sculpter-reference.h"
#include <sculpter/stroke/path.h>
#include <sculpter/geo/detail.h>
#include <sculpter/geo/region.h>
#include <string_view>
#include <soup/soup.h>
#include <algorithm>
#include <cstdio>
#include <numbers>
#include <cmath>
#include <stdexcept>

namespace {
using namespace XOS::TS;
using namespace XOS::TS::Sculpter;

void Check(bool condition) {
    if (!condition) {
        throw std::runtime_error("Invalid sculpt Soup behavior");
    }
}

/** @brief Four open quads around a common interior vertex. */
Soup Grid() {
    Soup result(9, 0, 9, 9, 0, 16, 4, 4, 16);
    for (unsigned i = 0; i < 9; ++i) {
        result.Vertices().View()[i]      = {float(i % 3), float(i / 3), 0};
        result.VerticesColor().View()[i] = {.1f * i, .4f, .7f};
        result.VerticesUv().View()[i]    = {.1f * i, .25f};
    }
    for (unsigned f = 0; f < 4; ++f) {
        const unsigned v                      = f % 2 + 3 * (f / 2);
        result.FacesVerticesStart().View()[f] = f * 4;
        result.FacesVerticesCount().View()[f] = 4;
        const unsigned ids[]                  = {v, v + 1, v + 4, v + 3};
        for (unsigned c = 0; c < 4; ++c) {
            result.FacesIndices().View()[f * 4 + c]    = ids[c];
            result.FacesVerticesUv().View()[f * 4 + c] = {.25f * f, .25f * c};
        }
    }
    return result;
}

/** @brief The 65 by 65 flat quad grid used by the captured Blender stroke records. */
void Reference() {
    constexpr unsigned n     = 65;
    constexpr unsigned faces = (n - 1) * (n - 1);
    Soup               soup(n * n, 0, 0, 0, 0, 4 * faces, faces, faces, 0);
    unsigned           f = 0;
    for (unsigned i = 0; i < n * n; ++i) {
        soup.Vertices().View()[i] = {float(i % n) / 32 - 1, float(i / n) / 32 - 1, 0};
        if (i % n == n - 1 || i / n == n - 1) {
            continue;
        }
        soup.FacesVerticesStart().View()[f] = 4 * f;
        soup.FacesVerticesCount().View()[f] = 4;
        const unsigned ids[]                = {i, i + 1, i + n + 1, i + n};
        std::copy_n(ids, 4, soup.FacesIndices().View().begin() + 4 * f);
        ++f;
    }
    Test::EmitSculptReference([&](const Brush& brush, const Sample& sample) {
        Session session(soup);
        Check(session.Apply(brush, sample));
        const auto result = session.Geometry();
        for (size_t i = 0; i < result->VerticesSize(); ++i) {
            const auto& p = result->positions_.Ref(i);
            std::printf(
                "%.9g,%.9g,%.9g\n", p[0], p[1], result->mask_.size() ? result->mask_.Ref(i) : p[2]);
        }
    });
}

/** @brief Shuffle wedges on either side of the small-fan threshold and check both rim ends. */
void CheckFan(unsigned n, bool open) {
    const unsigned count = open ? n - 1 : n;
    Soup           soup(n + 1, 0, 0, 0, 0, count * 3, 0, count, 0);
    soup.Vertices().View()[0] = {0, 0, 0};
    for (unsigned i = 0; i < n; ++i) {
        const double angle            = 2. * std::numbers::pi * i / n;
        soup.Vertices().View()[i + 1] = {float(std::cos(angle)), float(std::sin(angle)), 0};
    }
    for (unsigned f = 0; f < count; ++f) {
        const auto i                        = count - f - 1;
        soup.FacesVerticesCount().View()[f] = 3;
        auto ids                            = soup.FacesIndices().View().subspan(3 * f, 3);
        ids[0]                              = 0;
        ids[1]                              = i + 1;
        ids[2]                              = (i + 1) % n + 1;
    }
    Session               session(soup);
    const auto&           rings = *session.Geometry()->rings_;
    const Surface::Vertex pole(0);
    const auto            fan = rings.Fan(pole);
    Check(rings.IsBoundary(pole) == open && fan.size() == n);
    for (unsigned i = 0; i < n; ++i) {
        const auto expected = (i + n - 1) % n + 1;
        Check(rings.ToVertex(fan[i]).Index() == expected);
    }
    Check(session.ToSoup()->IsManifoldSurface());
}

/** @brief Drive a complete stroke without a window, a renderer or a Surface editor. */
void CheckPath() {
    const auto input = Grid();
    Session    session(input);
    const auto initial = session.Geometry();
    Brush      draw(Tool::DRAW);
    draw.strength_    = .12;
    const auto source = [] {
        return [step = 0]() mutable -> std::optional<StrokeRay> {
            if (step > 1) {
                return {};
            }
            const auto x = .9 + .2 * step++;
            return StrokeRay{
                { x, 1,  2},
                { 0, 0, -1},
                {.8, 0,  0}
            };
        };
    };
    /*
     * Cancelling on the first visible edit must suppress START and every later
     * preview notification, even when an observer cancels synchronously.
     */
    unsigned         callbacks = 0;
    std::stop_source stop;
    const auto       cancel = [&](StrokeEvent event) {
        ++callbacks;
        if (event == StrokeEvent::CHANGED) {
            stop.request_stop();
        }
    };
    Check(
        ApplyRayStroke(session, draw, source(), {}, cancel, stop.get_token()) ==
        StrokeResult::CANCELLED);
    Check(callbacks == 1 && session.Geometry() == initial && !session.Undo());

    /*
     * A cancellation in a resampled segment must not be followed by STEP,
     * INPUT or FINISH, even with a second ray waiting for delivery.
     */
    std::stop_source interrupted;
    unsigned         edits        = 0;
    const auto       cancelSecond = [&](StrokeEvent event) {
        Check(!interrupted.stop_requested());
        if (event == StrokeEvent::CHANGED && ++edits == 2) {
            interrupted.request_stop();
        }
    };
    Check(
        ApplyRayStroke(
            session, draw, source(), {.spacing_ = .1}, cancelSecond, interrupted.get_token()) ==
        StrokeResult::CANCELLED);
    Check(edits == 2 && session.Geometry() == initial && !session.Undo() && !session.Redo());
    bool caught = false;
    try {
        const auto fail = [](StrokeEvent event) {
            if (event == StrokeEvent::CHANGED) {
                throw std::runtime_error("Interrupted consumer");
            }
        };
        static_cast<void>(ApplyRayStroke(session, draw, source(), {}, fail));
    } catch (const std::runtime_error&) {
        caught = true;
    }
    Check(caught && session.Geometry() == initial && !session.Undo());
    Check(ApplyRayStroke(session, draw, source(), {.spacing_ = 0.}) == StrokeResult::INVALID);
    Check(ApplyRayStroke(session, draw, [] {
              return StrokeRay{
                  {8, 8,  2},
                  {0, 0, -1},
                  {1, 0,  0}
              };
          }) == StrokeResult::MISSED);
    int        changes = 0;
    const auto observe = [&](StrokeEvent event) { changes += event == StrokeEvent::CHANGED; };
    Check(ApplyRayStroke(session, draw, source(), {}, observe) == StrokeResult::COMMITTED);
    const auto final = session.Geometry();
    Check(changes == 2 && final != initial && session.UndoCount() == 1);
    Check(
        session.Undo() && session.Geometry() == initial && session.Redo() &&
        session.Geometry() == final);
    /*
     * An abandoned manual stroke must not consume an existing redo branch.
     */
    Check(session.Undo() && session.BeginStroke(draw));
    const Sample hit{
        {1., 1., 0.},
        {0., 0., 1.}
    };
    Check(session.Dab(hit));
    Check(!session.Dab(hit, stop.get_token()) && !session.EndStroke());
    Check(session.Geometry() == initial && session.Redo() && session.Geometry() == final);
    MaskOutline box{
        MaskShape::BOX, false, {{35, 35}, {65, 65}}
    };
    ProjectedMask mask(
        box,
        {
            .size_ = {100, 100}
    },
        0);
    Check(mask.Contains({0, 0, 0}) && !mask.Contains({.9, .9, 0}));
}

/** @brief Check detail transport and reject invalid indexed or flipped quad levels. */
void CheckDetail() {
    const glm::vec3 flat[] = {
        {0, 0, 0},
        {1, 0, 0},
        {1, 1, 0},
        {0, 1, 0}
    };
    const uint32_t face[] = {0, 1, 2, 3}, invalid[] = {0, 1, 2, 4};
    auto           points = std::vector<glm::vec3>(std::begin(flat), std::end(flat));
    points[0].z           = .3f;
    const auto level      = RebaseDetail(points, flat, flat, face);
    Check(level && *level == points && !RebaseDetail(points, flat, flat, invalid));
    std::swap(points[1], points[3]);
    Check(!RebaseDetail(flat, flat, points, face));
}

/** @brief Never publish an invalid input or silently discard an incompatible channel. */
void Reject(const Soup& input) {
    try {
        Session session(input);
    } catch (const std::invalid_argument&) {
        return;
    }
    throw std::runtime_error("Accepted invalid Soup");
}
}

/** @brief Execute without the Sr3D renderer. */
int main(int argc, char** argv) {
    if (argc == 2 && std::string_view(argv[1]) == "--reference") {
        Reference();
        return 0;
    }
    if (argc != 1) {
        return 2;
    }
    for (unsigned n : {8u, 24u, 25u, 26u, 1024u}) {
        CheckFan(n, false);
        CheckFan(n, true);
    }
    CheckPath();
    CheckDetail();
    auto       input = Grid();
    Session    session(input, 2);
    Session    foreign(input);
    const auto before = session.Geometry();
    const auto hit    = session.Raycast({1, 1, 2}, {0, 0, -1});
    Check(hit && hit->point_.z == 0);
    const auto frozen = session.FreezeRaycast();
    Brush      brush(Tool::DRAW, .83);
    Sample     dab{
            {1, 1, 0}
    };
    dab.view_ = {0, 0, 1};
    Check(session.BeginStroke(brush) && session.Dab(dab));
    auto       saved  = session.TakeSnapshot();
    const auto edited = session.Geometry();
    const auto after  = session.ToSoup();
    Check(after && after->IsManifoldSurface() && after->GetPosition(4).z > 0);
    Check(
        edited->rings_ == before->rings_ &&
        !edited->positions_.SharesStorageWith(before->positions_));
    Check(
        frozen({1, 1, 2}, {0, 0, -1})->point_.z == 0 &&
        session.Raycast({1, 1, 2}, {0, 0, -1})->point_.z > 0);
    Check(input.GetPosition(4).z == 0 && saved.IsValid());
    Check(std::ranges::equal(input.FacesIndices().View(), after->FacesIndices().View()));
    Check(std::ranges::equal(input.FacesVerticesUv().View(), after->FacesVerticesUv().View()));
    Check(std::ranges::equal(input.VerticesUv().View(), after->VerticesUv().View()));
    Check(std::ranges::equal(input.VerticesColor().View(), after->VerticesColor().View()));
    session.CancelStroke();
    Check(session.Geometry() == before && !session.Undo() && !foreign.Rollback(saved));
    Check(session.Rollback(saved) && session.Geometry() == edited);
    Check(
        session.Undo() && session.Geometry() == before && session.Redo() &&
        session.Geometry() == edited);
    Check(session.Undo() && session.Apply(brush, dab) && !session.Redo());
    for (int i = 0; i < 3; ++i) {
        Check(session.Apply(brush, dab));
    }
    Check(session.UndoCount() == 2 && session.Undo() && session.Undo() && !session.Undo());
    Check(!session.BeginStroke(Brush(Tool::DENSITY, 1.)));
    Session channels(input);
    Check(channels.Apply(Brush(Tool::MASK, .9), dab));
    const auto masked = channels.Geometry();
    Check(masked->mask_.Ref(4) > 0 && !masked->mask_.Ref(3));
    Check(channels.ApplyChannel(ChannelEdit::GROW) == ChannelStatus::EDITED);
    Check(channels.Geometry()->mask_.Ref(3) > 0 && !masked->mask_.Ref(3));
    Check(channels.Undo() && channels.Geometry() == masked && channels.Redo());
    Check(channels.ClearMask() && !channels.Geometry()->mask_.size());
    Check(channels.Apply(Brush(Tool::FACE_SET_PAINT, 1.1), dab));
    Check(channels.Geometry()->groups_.Ref(0) == 1);
    const auto painted = channels.TakeSnapshot();
    Check(channels.ApplyChannel(ChannelEdit::FILL_COLOR, {.1f, .2f, .3f}) == ChannelStatus::EDITED);
    Check(channels.ToSoup()->VerticesColor().View()[0] == glm::vec3(.1f, .2f, .3f));
    Check(
        channels.Rollback(painted) &&
        std::ranges::equal(
            channels.ToSoup()->VerticesColor().View(), input.VerticesColor().View()));
    std::stop_source stopped;
    stopped.request_stop();
    const auto frozenChannels = channels.Geometry();
    Check(
        channels.ApplyChannel(ChannelEdit::INVERT_MASK, {}, 1, stopped.get_token()) ==
            ChannelStatus::CANCELLED &&
        channels.Geometry() == frozenChannels);
    auto bad = Grid();
    bad.VerticesUv().Resize(1);
    Reject(bad);
    bad                          = Grid();
    bad.FacesIndices().View()[1] = 99;
    Reject(bad);
    bad                      = Grid();
    bad.Vertices().View()[1] = bad.Vertices().View()[0];
    Reject(bad);
    bad = Grid();
    std::reverse(bad.FacesIndices().View().begin(), bad.FacesIndices().View().begin() + 4);
    Reject(bad);
    std::puts("Direct Soup import, COW, raycast, history, attributes and rejection verified");
}
