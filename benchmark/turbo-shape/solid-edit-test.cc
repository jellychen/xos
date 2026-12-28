/**
 * @file solid-edit-test.cc
 * @brief Verifies joint face refits, closed-shell integrity and atomic rejection.
 */
#include <solid/solid.h>

#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <iostream>
#include <iomanip>
#include <string_view>
#include <vector>

namespace {
using namespace XOS::TS::Solid;
using Point  = glm::dvec3;
using Status = NetEditStatus;

/**
 * @brief Builds a box with an exactly integrable biquadratic roof.
 * @param lift Height of the central pole over the rim.
 * @param all Whether walls and floor also use polynomial supports.
 * @return Checked source body.
 */
Body Roof(double lift, bool all) {
    const std::array<Point, 8> vertices{
        {{0., 0., 0.},
         {2., 0., 0.},
         {2., 2., 0.},
         {0., 2., 0.},
         {0., 0., 1.},
         {2., 0., 1.},
         {2., 2., 1.},
         {0., 2., 1.}}
    };
    constexpr unsigned rings[][4] = {
        {0, 3, 2, 1},
        {0, 1, 5, 4},
        {1, 2, 6, 5},
        {2, 3, 7, 6},
        {3, 0, 4, 7},
        {4, 5, 6, 7}
    };
    std::vector<TrimmedFace> faces;
    for (const auto& r : rings) {
        const auto o = vertices[r[0]], u = vertices[r[1]] - o, v = vertices[r[3]] - o;
        Surface    s;
        if (all || faces.size() == 5) {
            std::array<Point, 9> points;
            for (unsigned k = 0; k < 9; ++k) {
                points[k] = o + (.5 * (k % 3)) * u + (.5 * (k / 3)) * v;
            }
            if (faces.size() == 5) {
                points[4].z += lift;
            }
            s = Bezier(3, 3, points);
        } else {
            s = Surface::Plane({o, u, v});
        }
        faces.push_back({
            s, false, {r[0], r[1], r[2], r[3]},
              {}
        });
    }
    return Body::FromPatches(vertices, faces);
}

/**
 * @brief Checks every face report against an independent grid of support evaluations.
 * @param body Original snapshot.
 * @param result Finished transaction.
 * @param edits Ordered input requests.
 * @return True for a closed body within every stated bound.
 */
bool Verified(const Body& body, const NetEdited& result, std::span<const FaceEdit> edits) {
    if (!result || !result.body_.Check() || !result.body_.Shell().IsClosedManifold() ||
        result.faces_.size() != edits.size() ||
        result.body_.Shell().edges_ != body.Shell().edges_) {
        return false;
    }
    for (std::size_t i = 0; i < edits.size(); ++i) {
        const auto& request = edits[i];
        const auto& report  = result.faces_[i];
        const auto  f       = request.face_;
        if (report.face_ != f || report.after_.degree_ != request.degree_ ||
            report.before_.count_ != ControlNets::FaceNet(body, f).count_ ||
            report.after_.count_ != ControlNets::FaceNet(result.body_, f).count_) {
            return false;
        }
        for (unsigned u = 0; u <= 16; ++u) {
            for (unsigned v = 0; v <= 16; ++v) {
                const glm::dvec2 uv{u / 16., v / 16.};
                const auto       a = body.Shell().FacePoint(f, uv),
                           b       = result.body_.Shell().FacePoint(f, uv);
                if (!a || !b || glm::distance(*a, *b) > report.bound_ + 1.e-13) {
                    return false;
                }
            }
        }
    }
    for (const auto& e : result.edges_) {
        if (!e.angle_after_deg_ || !std::isfinite(*e.angle_after_deg_)) {
            return false;
        }
        if (e.kind_ == EdgeEdit::HELD && e.moved_at_most_ != 0.) {
            return false;
        }
    }
    return true;
}

/**
 * @brief Streams one original STEP body and the expected post-edit report to SolidCore.
 * @param source Unmodified snapshot.
 * @param edits Ordered requests.
 * @param result Verified output.
 * @return True for a complete frame.
 */
bool Emit(const Body& source, std::span<const FaceEdit> edits, const NetEdited& result) {
    const auto file = StepCrossing::Write(source);
    if (!file) {
        return false;
    }
    std::cout << std::setprecision(17) << file->size() << ' ' << edits.size();
    for (const auto& e : edits) {
        std::cout << ' ' << e.face_ << ' ' << e.degree_[0] << ' ' << e.degree_[1] << ' '
                  << e.spans_[0] << ' ' << e.spans_[1];
    }
    for (const auto& report : result.faces_) {
        const auto net = ControlNets::FaceNet(result.body_, report.face_);
        std::cout << ' ' << report.face_ << ' ' << report.bound_;
        for (const auto& axis : net.knots_) {
            for (double t : axis) {
                std::cout << ' ' << t;
            }
        }
        for (const auto& p : net.points_) {
            std::cout << ' ' << p.x << ' ' << p.y << ' ' << p.z;
        }
    }
    std::cout << ' ' << result.edges_.size();
    for (const auto& e : result.edges_) {
        std::cout << ' ' << e.edge_ << ' ' << static_cast<int>(e.kind_) << ' ' << e.moved_at_most_
                  << ' ' << *e.angle_after_deg_;
    }
    std::cout << '\n' << *file;
    return bool(std::cout);
}

/**
 * @brief Exercises both single selections and batches with opposite edge orientations.
 * @param i Deterministic input index.
 * @param emit Whether to produce a SolidCore replay frame.
 * @param elapsed Accumulated time inside EditNets only.
 * @return True after validation, undo and redo.
 */
bool Trial(unsigned i, bool emit, std::chrono::nanoseconds& elapsed) {
    const auto            lift   = (double(i % 37) - 18.) / 32.;
    const auto            body   = Roof(lift, i % 3 != 0);
    const auto            old    = ControlNets::FaceNet(body, 5);
    const unsigned        degree = 2 + i % 4;
    const auto            spans  = 1 + (i / 4) % 4;
    std::vector<FaceEdit> edits{
        {5, {degree, degree}, {spans, spans}}
    };
    if (i % 3) {
        edits.push_back({
            2, {degree, degree},
             { spans,  spans}
        });
    }
    if (i % 3 == 2) {
        for (unsigned face : {4, 3, 0, 1}) {
            edits.push_back({
                face, {degree, degree},
                 { spans,  spans}
            });
        }
    }
    const auto start  = std::chrono::steady_clock::now();
    const auto result = ControlNets::EditNets(body, edits, {1.e-7});
    elapsed += std::chrono::duration_cast<std::chrono::nanoseconds>(
        std::chrono::steady_clock::now() - start);
    if (!Verified(body, result, edits) ||
        std::abs(result.body_.Volume() - (4. + lift * 4. / 9.)) > 1.e-8 ||
        result.edges_.size() != (i % 3 == 0   ? 4
                                 : i % 3 == 1 ? 7
                                              : 12)) {
        std::cerr << "trial=" << i << " status=" << int(result.status_)
                  << " face=" << result.face_.value_or(99) << " edge=" << result.edge_.value_or(99)
                  << " volume=" << result.body_.Volume() << " bound=" << result.bound_ << '\n';
        return false;
    }
    const auto count = std::count_if(result.edges_.begin(), result.edges_.end(), [](const auto& e) {
        return e.kind_ == EdgeEdit::INNER;
    });
    if (count != (i % 3 == 0 ? 0 : i % 3 == 1 ? 1 : 12)) {
        return false;
    }
    if (i < 6 && !result.body_.Triangulate(.02)) {
        return false;
    }
    if (emit && !Emit(body, edits, result)) {
        return false;
    }
    BodyHistory history;
    return history.Commit(body) && history.Commit(result.body_) && history.Undo() &&
           ControlNets::FaceNet(history.Current(), 5).points_ == old.points_ && history.Redo() &&
           ControlNets::FaceNet(history.Current(), 5).points_ ==
               ControlNets::FaceNet(result.body_, 5).points_;
}

/**
 * @brief Reduces a quartic roof whose first two derivatives vanish at the adjoining flat roof.
 * @return True when KEEP detects the curvature loss and explicit G0 still produces a solid.
 */
bool CheckEditContinuity() {
    const std::array<Point, 12> p{
        {{0., 0., 0.},
         {1., 0., 0.},
         {2., 0., 0.},
         {0., 1., 0.},
         {1., 1., 0.},
         {2., 1., 0.},
         {0., 0., 1.},
         {1., 0., 1.},
         {2., 0., 1.},
         {0., 1., 1.},
         {1., 1., 1.},
         {2., 1., 1.}}
    };
    constexpr unsigned rings[][4] = {
        {0, 3,  4,  1},
        {1, 4,  5,  2},
        {0, 1,  7,  6},
        {1, 2,  8,  7},
        {2, 5, 11,  8},
        {5, 4, 10, 11},
        {4, 3,  9, 10},
        {3, 0,  6,  9},
        {7, 8, 11, 10}
    };
    std::vector<TrimmedFace> faces;
    for (const auto& r : rings) {
        const auto o = p[r[0]];
        faces.push_back({
            Surface::Plane({o, p[r[1]] - o, p[r[3]] - o}
            ), false, {r[0], r[1], r[2], r[3]},
            {}
        });
    }
    std::array<Point, 15> poles;
    for (unsigned i = 0; i < 15; ++i) {
        poles[i] = {.25 * (i % 5), .5 * (i / 5), i == 6 ? 1.25 : 1.};
    }
    faces.push_back({
        Bezier(5, 3, poles), false, {6, 7, 10, 9},
            {}
    });
    const auto                    source = Body::FromPatches(p, faces);
    const std::array<FaceEdit, 1> edits{{{9, {2, 2}, {1, 1}}}};
    const auto                    keep = ControlNets::EditNets(source, edits, {1.});
    const auto g0 = ControlNets::EditNets(source, edits, {1., NetContinuity::G0});
    if (keep.status_ != Status::CONTINUITY_LOST || keep.body_ || keep.orders_[0] != 2 ||
        keep.orders_[1] != 0 || !Verified(source, g0, edits)) {
        std::cerr << "continuity " << int(keep.status_) << " " << int(g0.status_) << " "
                  << keep.orders_[0] << " " << keep.orders_[1] << '\n';
        return false;
    }
    return true;
}

/**
 * @brief Verifies atomic failures and exact tolerance thresholds.
 * @return True when the source is unchanged and no rejected candidate escapes.
 */
bool Guards() {
    const auto body     = Roof(.75, true);
    const auto original = ControlNets::FaceNet(body, 5);
    const auto refused  = [&](std::initializer_list<FaceEdit> edits, double tol, Status why) {
        const auto result = ControlNets::EditNets(body, edits, {tol});
        return !result && !result.body_ && result.faces_.empty() && result.edges_.empty() &&
               result.status_ == why && ControlNets::FaceNet(body, 5).points_ == original.points_;
    };
    const std::array<FaceEdit, 1> edit{{{5, {1, 2}, {3, 2}}}};
    const auto loose = ControlNets::EditNets(body, edit, {2., NetContinuity::G0});
    if (!Verified(body, loose, edit)) {
        std::cerr << "loose " << int(loose.status_) << '\n';
        return false;
    }
    const auto bound = loose.faces_.front().bound_;
    return bound > 0. &&
           Verified(
               body,
               ControlNets::EditNets(
                   body,
                   edit,
                   {
                       bound
    }),
               edit) &&
           refused({edit.front()}, std::nextafter(bound, 0.), Status::PAST_TOLERANCE) &&
           refused({}, 1., Status::ARGUMENT) && refused({{5}}, 0., Status::ARGUMENT) &&
           refused({{5}, {5}}, 1., Status::ARGUMENT) && refused({{5}, {6}}, 1., Status::NET) &&
           refused({{5, {0, 1}}}, 1., Status::ARGUMENT) &&
           refused({{5, {2, 2}, {0, 1}}}, 1., Status::ARGUMENT) &&
           refused({{5, {3, 3}, {512, 512}}}, 1., Status::TOO_MANY_SAMPLES) &&
           refused({{5}, {2, {2, 2}}}, 1., Status::SPANS_DIFFER) && body.Check();
}
}

/**
 * @brief Runs reproducible transactional checks in either scheduling mode.
 * @param argc Argument count.
 * @param argv Optional reference stream switch.
 * @return Zero when all checks passed.
 */
int main(int argc, char** argv) {
    std::chrono::nanoseconds elapsed{};
    const bool               emit = argc == 2 && std::string_view(argv[1]) == "--emit";
    for (unsigned i = 0; i < 192; ++i) {
        if (!Trial(i, emit, elapsed)) {
            return 1;
        }
    }
    if (!Guards() || !CheckEditContinuity()) {
        return 2;
    }
    if (emit) {
        std::cerr << elapsed.count() << '\n';
    } else {
        std::cout << "control net edits passed 192 bodies and refusal checks\n";
    }
}
