/**
 * @file develop-trial.h
 * @brief Replays chart coordinates, smooth pieces, cubic bounds and blend sections.
 */

#ifndef TS_TEST_SOLID_DEVELOP_TRIAL_H
#define TS_TEST_SOLID_DEVELOP_TRIAL_H

#include <solid/solid.h>

#include <chrono>
#include <cmath>
#include <iostream>
#include <stdexcept>
#include <glm/geometric.hpp>

namespace XOS::TS::Solid::Trial {

/**
 * @brief Compares developments using the same numeric inputs as SolidCore.
 * @param timing Repeat the expensive operations eight times.
 */
inline void DevelopTrial(bool timing) {
    const auto read = []() {
        double x;
        if (!(std::cin >> x) || !std::isfinite(x)) {
            throw std::runtime_error("invalid development number");
        }
        return x;
    };
    const auto count = []() {
        unsigned n;
        if (!(std::cin >> n) || n > 65536) {
            throw std::runtime_error("invalid development count");
        }
        return n;
    };
    const auto uv     = [&]() { return glm::dvec2{read(), read()}; };
    const auto point  = [&]() { return glm::dvec3{read(), read(), read()}; };
    const auto spline = [&](bool planar) {
        std::vector<double> knots(count());
        for (auto& x : knots) {
            x = read();
        }
        std::vector<glm::dvec4> controls(count());
        for (auto& h : controls) {
            const auto p = point();
            h            = planar ? glm::dvec4(p.x, p.y, 0., p.z) : glm::dvec4(p, read());
        }
        const auto degree = static_cast<unsigned>(knots.size() - controls.size() - 1);
        auto       space  = Basis::Adopt(degree, std::move(knots));
        if (!space) {
            throw std::runtime_error("bad development knots");
        }
        return Curve::Adopt(std::move(*space), std::move(controls)).value();
    };
    const auto write = [](auto v) { std::cout << ' ' << v; };
    const auto pair  = [&](glm::dvec2 v) {
        write(v.x);
        write(v.y);
    };
    const auto triple = [&](glm::dvec3 v) {
        pair(glm::dvec2(v));
        write(v.z);
    };
    const auto cubic = [&](const PlanarCubic& c) {
        for (auto p : c) {
            pair(p);
        }
    };
    const auto optional = [&](const auto& p) {
        write(p.has_value());
        if (p) {
            pair(*p);
        }
    };
    const auto measure = [&](const auto& query) {
        const auto start  = std::chrono::steady_clock::now();
        auto       result = query();
        if (timing) {
            for (int i = 1; i < 8; ++i) {
                result = query();
            }
        }
        const auto duration = std::chrono::steady_clock::now() - start;
        write(timing ? std::chrono::duration_cast<std::chrono::nanoseconds>(duration).count() : 0);
        return result;
    };

    std::size_t id;
    while (std::cin >> id) {
        const auto kind = count();
        std::cout << id;
        if (kind != 2 && kind != 3) {
            write(0);
        }
        if (kind == 0 || kind == 3) {
            const auto      form   = count();
            const double    radius = read(), angle = read(), depth = read();
            const PlaneForm frame{point(), point(), point()};
            const auto      makeChart = [&]() {
                return form == 0   ? SheetChart::Plane(frame, depth)
                            : form == 1 ? SheetChart::Cylinder(radius, depth, frame)
                                        : SheetChart::Cone(radius, angle, depth, frame);
            };
            if (kind == 0) {
                const auto   chart = makeChart();
                const auto   p = uv(), flat = uv();
                const double near = read();
                optional(chart ? chart->Point(p) : std::nullopt);
                optional(chart ? chart->Param(flat, near) : std::nullopt);
                const auto j = chart ? chart->Jacobian(p) : std::nullopt;
                write(j.has_value());
                if (j) {
                    pair((*j)[0]);
                    pair((*j)[1]);
                }
            } else {
                const auto target = read();
                const auto curve  = spline(true);
                const auto result = measure([&]() {
                    const auto chart = makeChart();
                    return chart ? FlattenCurves(*chart, {&curve, 1}, target) : std::nullopt;
                });
                if (!result) {
                    write(0);
                } else {
                    const auto& edge = result->at(0);
                    write(edge.index() + 1);
                    if (const auto* l = std::get_if<PlanarLine>(&edge)) {
                        pair((*l)[0]);
                        pair((*l)[1]);
                    } else if (const auto* a = std::get_if<CircularArc>(&edge)) {
                        pair(a->center_);
                        write(a->radius_);
                        write(a->start_);
                        write(a->sweep_);
                    } else if (const auto* c = std::get_if<Curve>(&edge)) {
                        for (auto p : c->Controls()) {
                            pair(glm::dvec2(p));
                            write(p.w);
                        }
                    } else {
                        const auto& spans = std::get<std::vector<FlatSpan>>(edge);
                        write(spans.size());
                        for (const auto& s : spans) {
                            pair(s.range_);
                            write(s.bound_);
                            cubic(s.controls_);
                        }
                    }
                }
            }
        } else if (kind == 1) {
            DerivativeRates c, g;
            for (auto& x : c) {
                x = read();
            }
            for (auto& x : g) {
                x = read();
            }
            const auto   span = uv();
            const double tol = read(), fourth = HermiteFourth(c, g), step = span.y - span.x;
            const auto   a = uv(), d = uv(), b = uv(), e = uv();
            write(fourth);
            write(HermiteRemainder(step, fourth));
            cubic(HermiteCubic(a, d, b, e, step));
            const auto nodes = HermiteNodes(
                [&](double x, double y) { return HermiteRemainder(y - x, fourth); }, span, tol);
            write(nodes.has_value());
            if (nodes) {
                for (auto t : *nodes) {
                    write(t);
                }
            }
        } else if (kind == 2) {
            const auto              form = count();
            const auto              span = uv();
            std::optional<Curve>    curve;
            std::vector<glm::dvec3> chain;
            SmoothSource            source;
            if (!form) {
                source = SpatialLine{point(), point()};
            } else if (form <= 2) {
                const auto p = point(), x = point(), y = point();
                const auto radii = uv();
                source = AngularConic{p, x * radii.x, y * (form == 1 ? radii.x : radii.y)};
            } else if (form == 3) {
                chain.resize(count());
                for (auto& p : chain) {
                    p = point();
                }
                source = std::span<const glm::dvec3>(chain);
            } else {
                curve  = spline(false);
                source = std::cref(*curve);
            }
            const auto pieces = measure([&]() { return SmoothPieces(source, span); });
            write(pieces ? pieces->size() : 0);
            if (pieces) {
                for (const auto& piece : *pieces) {
                    const auto limits = piece.Span();
                    pair(limits);
                    for (auto v : piece.Rates()) {
                        write(v);
                    }
                    write(piece.Slack());
                    for (double t : {limits.x, .5 * (limits.x + limits.y), limits.y}) {
                        const auto [p, d] = piece.At(t).value();
                        triple(p);
                        triple(d);
                    }
                }
            }
        } else if (kind == 4) {
            write(ZoneToleranceForSize(read()));
            const auto              stations = count();
            const auto              leave    = point();
            std::vector<glm::dvec3> points(count());
            for (auto& p : points) {
                p = point();
            }
            std::vector<SpatialLine> ends(count());
            for (auto& segment : ends) {
                segment = {point(), point()};
            }
            const auto frames = PointFrames(points, leave, stations);
            write(frames ? frames->size() : 0);
            if (frames) {
                for (const auto& f : *frames) {
                    triple(f.point_);
                    triple(f.leave_);
                    triple(f.bend_);
                    triple(f.bend_change_);
                }
            }
            const auto turns = OpenSectionTurns(ends);
            write(turns.has_value());
            if (turns) {
                for (bool turn : *turns) {
                    write(turn);
                }
            }
        } else if (kind == 5) {
            const auto      form   = count();
            const double    radius = read(), other = read(), height = read();
            const PlaneForm frame{point(), point(), point()};
            Surface         surface;
            if (form == 0) {
                surface = Surface::Plane(frame);
            } else if (form < 5) {
                const auto tag = form == 3   ? AxialKind::SPHERE
                                 : form == 4 ? AxialKind::TORUS
                                             : AxialKind::LINEAR;
                surface        = Surface::Axial(
                    {tag,
                            radius,
                     form == 1 ? radius : other,
                            height,
                            frame.origin_,
                            frame.du_,
                            glm::cross(frame.du_, frame.dv_)});
            } else {
                std::vector<double> u(count());
                for (auto& t : u) {
                    t = read();
                }
                std::vector<double> v(count());
                for (auto& t : v) {
                    t = read();
                }
                const auto width = count(), heightCount = count();
                if (width > 100 || heightCount > 100) {
                    throw std::runtime_error("excessive probe control net");
                }
                const auto x = Basis::Create(static_cast<unsigned>(u.size() - width - 1), u);
                const auto y = Basis::Create(static_cast<unsigned>(v.size() - heightCount - 1), v);
                std::vector<glm::dvec4> poles(width * heightCount);
                for (auto& h : poles) {
                    const auto xyz = point();
                    h              = glm::dvec4(xyz, read());
                }
                if (x && y) {
                    surface = Surface::Nurbs(*x, *y, poles);
                }
            }
            const auto   params = uv();
            const auto   target = point();
            const double accept = read();
            write(bool(surface));
            if (surface) {
                const auto jet = surface.Jet(params.x, params.y, 1);
                write(jet.has_value());
                if (jet) {
                    triple(jet->point_);
                    triple(jet->du_);
                    triple(jet->dv_);
                }
                optional(SurfaceProjector(surface).Project(target, accept));
                const auto* net = surface.ControlNet();
                write(net != nullptr);
                if (net) {
                    for (const auto& axis : net->basis_) {
                        write(axis.Degree());
                    }
                    for (const auto& axis : net->basis_) {
                        write(axis.Count());
                    }
                    for (const auto& axis : net->basis_) {
                        for (auto k : axis.Knots()) {
                            write(k);
                        }
                    }
                    for (auto h : net->controls_) {
                        triple(glm::dvec3(h));
                        write(h.w);
                    }
                }
            }
        } else {
            throw std::runtime_error("unknown development query");
        }
        std::cout << '\n';
    }
}

}

#endif
