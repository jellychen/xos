// Minimal Solid-only reproducer for SOLID-001 through SOLID-003. See SOLID-ISSUES.md.
#include "solid/blend/curvature-section.h"
#include "solid/held/held-kernel.h"
#include "solid/io/geometry.h"
#include "solid/offset/offset.h"
#include "solid/split/split.h"
#include <array>
#include <cmath>
#include <iostream>
#include <numbers>

namespace CAD = XOS::TS::Solid;

int main() {
    const auto  box = CAD::Box(glm::dvec3(40.), glm::dvec3(-20.));
    std::string step;
    if (!CAD::SaveGeometry(box, CAD::GeometryFormat::STEP, step)) {
        return 2;
    }
    const auto input = CAD::LoadGeometry(step);
    if (!input || input.bodies_.size() != 1) {
        return 2;
    }
    const auto   rounded = CAD::Fillet(input.bodies_.front(), 0, 5.);
    const double area    = 1600. - 25. * (1. - std::numbers::pi / 4.);
    auto         closed  = [](const CAD::Body& b) { return b && b.Shell().IsClosedManifold(); };
    auto         near    = [](double a, double b) { return std::abs(a - b) < 1.e-5; };
    if (!closed(rounded) || !near(rounded.Volume(), 40. * area)) {
        return 2;
    }

    const auto moved = CAD::OffsetFaces(rounded, std::array<size_t, 1>{2}, 5.);
    const bool push  = closed(moved) && near(moved.Volume(), 45. * area);
    std::cout << "SOLID-001 pass=" << push << " status=" << int(moved.Status()) << '\n';

    const auto split = CAD::SplitBody(
        rounded,
        {
            rounded.Centroid(), {0, 1, 0},
             {0, 0, 1}
    });
    const bool cut = split && split->front_.size() == 1 && split->back_.size() == 1 &&
                     closed(split->front_[0]) && closed(split->back_[0]) &&
                     near(split->front_[0].Volume() + split->back_[0].Volume(), rounded.Volume());
    std::cout << "SOLID-002 pass=" << cut << " result=" << bool(split) << '\n';

    const auto stock = CAD::HeldKernel::Hold(box);
    if (!stock) {
        return 2;
    }
    const auto picks = std::array{box.Shell().EdgePoint(0, .5).value()};
    bool       conic = true;
    for (double b : {.001, .002}) {
        const auto result = CAD::HeldKernel::FilletTwoDistances(*stock, picks, {5., b});
        const auto raw    = CAD::Detail::CurvatureBlend(
            box,
            std::array{
                CAD::EdgeBlend{0, CAD::BlendKind::DISTANCES, 5., b}
        });
        const double volume = 64000. - 200. * b * (1. - std::numbers::pi / 4.);
        const bool   pass   = result && closed(result->Native()) &&
                          near(result->Native().Volume(), volume) && closed(raw) &&
                          near(raw.Volume(), volume);
        std::cout << "SOLID-003 b=" << b << " pass=" << pass << " status=" << int(raw.Status())
                  << '\n';
        conic &= pass;
    }
    return push && cut && conic ? 0 : 1;
}
