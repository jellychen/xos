/**
 * @file solid-taper-compare.cc
 * @brief Tests obstructed rounds on narrowing plates with tall back walls.
 */
#include <solid/solid.h>
#include <array>
#include <cmath>
#include <iomanip>
#include <iostream>
#include <numbers>
#include <stdexcept>
#include <string_view>

namespace {
using namespace XOS::TS::Solid;
using Point = glm::dvec3;

/**
 * @brief Fails independently of the build's assertion setting.
 * @param ok Mandatory condition.
 * @param label Diagnostic.
 */
void Require(bool ok, const char* label) {
    if (!ok) {
        throw std::runtime_error(label);
    }
}

/**
 * @brief Forms the analytical ledge with one connected planar shell.
 * @param y Width between the front edge and the wall at X equal to 40.
 * @return Stock with a 15 mm plate and 45 mm wall.
 */
Body Ledge(double y) {
    std::vector<Point> pts;
    for (double x : {0., 40.}) {
        const auto w = x == 0. ? 20. : y;
        pts.insert(
            pts.end(),
            {
                {x,  0.,   0.},
                {x,   w,   0.},
                {x,   w, -15.},
                {x, 30., -15.},
                {x, 30.,  30.},
                {x,   w,  30.},
                {x,   w,  15.},
                {x,  0.,  15.}
        });
    }
    std::vector<PlanarFace> faces;
    for (unsigned i = 0; i < 8; ++i) {
        const unsigned j = (i + 1) % 8;
        faces.push_back({
            {i, j, j + 8, i + 8},
            {},
            {},
            false
        });
    }
    faces.push_back({
        {7, 6, 5, 4, 3, 2, 1, 0},
        {},
        {},
        false
    });
    faces.push_back({
        {8, 9, 10, 11, 12, 13, 14, 15},
        {},
        {},
        false
    });
    return Body::FromFaces(pts, faces);
}

/**
 * @brief Evaluates the closed transverse area of the actual fitted polynomial section.
 * @details Both contact radii pass through the old corner and contribute zero to Green's
 * integral there. Three nodes on each cubic span integrate the degree-five integrand.
 * @param body Rounded plate with one curved support.
 * @param taper Source endpoint and its oriented law.
 * @return Fitted cross-sectional area at unit radius.
 */
double Section(const Body& body, const FilletTaper& taper) {
    for (const auto& face : body.Shell().geometry_->surfaces_) {
        const auto* net = face.ControlNet();
        if (!net) {
            continue;
        }
        const auto knots    = net->basis_[1].Knots();
        double     integral = 0.;
        const auto density  = [&](double t) {
            const auto j = face.Jet(0., t, 1).value();
            const auto d = j.point_ - taper.start_;
            return d.y * j.dv_.z - d.z * j.dv_.y;
        };
        for (std::size_t i = 1; i < knots.size(); ++i) {
            const double a = knots[i - 1], b = knots[i];
            if (a == b) {
                continue;
            }
            const double center = (a + b) * .5, step = .5 * (b - a) * std::sqrt(.6);
            integral +=
                (b - a) *
                (5. * (density(center - step) + density(center + step)) + 8. * density(center)) /
                18.;
        }
        const auto r = taper.spline_.Evaluate(0.).value();
        return std::abs(integral) / (2. * r * r);
    }
    throw std::runtime_error("missing section");
}

/**
 * @brief Integrates the squared radius independently of the surface solver.
 * @param law Cubic law on eight equal knot spans.
 * @return Integral along the length from four-point Gauss integration of the squared radius.
 */
double SquaredIntegral(const RadiusSpline& law) {
    double sum = 0.;
    for (unsigned k = 0; k < 8; ++k) {
        for (double sign : {-1., 1.}) {
            const auto square = [&](double x) {
                const auto r = law.Evaluate((2. * k + 1. + sign * x) / 16.).value();
                return r * r;
            };
            sum += .34785484513745386 * square(.8611363115940526) +
                   .6521451548625461 * square(.3399810435848563);
        }
    }
    return 40. * sum / 16.;
}

/**
 * @brief Verifies taper ordinates, body integrity and invariance of the original solid.
 * @param y Narrow width.
 * @param radius Requested blend.
 * @param emit Write each successful case for external comparison.
 */
void Check(double y, double radius, bool emit) {
    const auto  stock = HeldKernel::Hold(Ledge(y)).value();
    const Point pick{20., 0., 15.};
    const auto  before = stock.Native().Volume();
    Require(std::abs(before - (42000. - 600. * y)) < 1.e-8, "input mass");
    const auto result = HeldKernel::FilletTapered(stock, {&pick, 1}, radius);
    Require(result && result->tapers_.size() == 1 && result->tapers_[0], "no taper");
    const auto& taper = *result->tapers_[0];
    const auto& law   = taper.spline_;
    const auto& body  = result->body_.Native();
    const auto& shell = body.Shell();
    const auto  poles = law.Profile().Controls();
    Require(
        poles.size() == 11 && law.Profile().Space().Degree() == 3 && shell.vertices_.size() == 18 &&
            shell.edges_.size() == 27 && shell.faces_.size() == 11 && body.Check() &&
            shell.IsClosedManifold() && body.Triangulate(.03),
        "invalid ledge");
    const auto coefficient = Section(body, taper);
    const auto optimal     = 1. - std::numbers::pi / 4.;
    Require(std::abs(coefficient - optimal) < 1.e-4 * optimal, "section fit");
    const auto removed = coefficient * SquaredIntegral(law);
    Require(
        removed > 0. && std::abs(before - body.Volume() - removed) < removed * 1.e-9,
        "sector integral");
    for (unsigned i = 0; i <= 128; ++i) {
        const auto u = double(i) / 128.;
        const auto r = law.Evaluate(taper.start_.x == 0. ? u : 1. - u).value();
        Require(
            r > 0. && r <= radius + 1.e-12 &&
                r <= .9 * std::min(15., std::lerp(20., y, u)) + 1.e-10,
            "wall clearance");
    }
    Require(before == stock.Native().Volume() && stock.Native().Check(), "source changed");
    if (emit) {
        std::cout << y << ' ' << radius << ' ' << taper.start_.x;
        for (const auto& p : poles) {
            std::cout << ' ' << p.x;
        }
        std::cout << ' ' << body.Area() << ' ' << body.Volume() << '\n';
    }
}

/**
 * @brief Tests the unchanged constant branch, ambiguous picks and atomic cancellation.
 */
void Reject() {
    const auto       stock = HeldKernel::Hold(Ledge(2.)).value();
    const Point      pick{20., 0., 15.};
    const std::array picks{pick};
    const auto       small = HeldKernel::FilletTapered(stock, picks, 1.);
    Require(
        small && small->tapers_.size() == 1 && !small->tapers_[0] && small->body_.Native().Check(),
        "constant");
    Require(
        !HeldKernel::FilletTapered(stock, {}, 3.) &&
            !HeldKernel::FilletTapered(stock, picks, -1.) &&
            !FilletTaper::Fit(stock.Native(), Point(1.e6), 3.) &&
            !FilletTaper::Fit(stock.Native(), pick, NAN),
        "bad taper");
    {
        CancelToken token;
        WorkScope   scope(token);
        token.Cancel();
        Require(
            !HeldKernel::FilletTapered(stock, picks, 3.) &&
                !FilletTaper::Fit(stock.Native(), pick, 3.),
            "cancel");
    }
    Require(
        stock.Native().Check() && std::abs(stock.Native().Volume() - 40800.) < 1.e-9, "rollback");
}
}

/**
 * @brief Runs all 64 ledges with optional output for a three-way comparison.
 * @param argc Number of arguments.
 * @param argv Optional --compare flag.
 * @return Zero for a complete test run.
 */
int main(int argc, char** argv) {
    try {
        const bool emit = argc == 2 && std::string_view(argv[1]) == "--compare";
        Require(argc == 1 || emit, "unknown argument");
        std::cout << std::setprecision(17);
        Reject();
        for (unsigned i = 1; i <= 64; ++i) {
            const auto width = 1. + .5 * (i % 8);
            Check(width, i == 2 ? 3. : width + .25 + i / 8, emit);
        }
        if (!emit) {
            std::cout << "tapers=64 constant=1 cancellation=ok\n";
        }
        return 0;
    } catch (const std::exception& e) {
        std::cerr << e.what() << '\n';
        return 1;
    }
}
