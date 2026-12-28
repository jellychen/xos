/** @file regions.cc
 * @brief Derive bounded sketch faces without joining or trimming the source strokes.
 */
#include "exact.h"
#include "boundary-snap.h"
#include "solid/curve/closest.h"
#include "solid/curve/recognition.h"
#include <numbers>
#include "solid/construct/extrude.h"
#include "solid/curve/crossings.h"
#include "solid/tessellation/planar-mesh.h"
#include <algorithm>
#include <map>
#include <set>

namespace XOS::Sr3d::Detail {
namespace {
using UV                  = glm::dvec2;
using Curve               = CAD::Curve;
constexpr double eps      = 1.e-7;
constexpr size_t maxSpans = 4096;

// Retain the analytic cylinder primitive for subsequent bore and face booleans.
// Never promote a circular sector, a ring with holes, or a collection of disjoint arcs.
std::optional<CAD::SpatialArc> RoundProfile(std::span<const Curve> curves, const CurveSection& section) {
    if (section.ends_.size() != 1 || curves.size() < 2) return {};
    auto first = CAD::RecognizeCircle(curves.front());
    if (!first) return {};
    double angle = 0.;
    for (const auto& span : curves) {
        auto arc = CAD::RecognizeCircle(span);
        if (!arc || glm::distance(arc->center_, first->center_) > 1.e-8 ||
            std::abs(arc->radius_ - first->radius_) > 1.e-8 ||
            glm::dot(arc->axis_, first->axis_) < .999999999) return {};
        angle += arc->end_ - arc->start_;
    }
    if (std::abs(angle - 2. * std::numbers::pi) > 1.e-8) return {};
    return first;
}

double Cross(UV a, UV b) {
    return a.x * b.y - a.y * b.x;
}

glm::dvec3 Point(glm::dvec4 p) {
    return glm::dvec3(p) / p.w;
}

// A straight Bézier still needs an affine line parameter in the planar graph.
// Keep the source spline intact and reject folds or nonpositive rational weights.
void NormalizeStraightSpan(Curve& curve) {
    if (curve.Space().Degree() == 1) return;
    const auto p = curve.Controls();
    const auto start = Point(p.front()), end = Point(p.back());
    const double length = glm::distance(start, end);
    if (!(length > eps)) return;
    const auto axis = (end - start) / length;
    double previous = 0.;
    for (auto pole : p) {
        if (!(pole.w > 0.)) return;
        auto delta = Point(pole) - start;
        double along = glm::dot(delta, axis);
        if (along < previous || glm::length(delta - axis * along) > 1.e-10) return;
        previous = along;
    }
    if (auto line = Curve::LineChecked(start, end)) curve = std::move(*line);
}

struct Span {
    Curve               curve;
    UV                  lo, hi;
    std::vector<double> cuts;

    Span(Curve c, const SketchPlane& plane) : curve(std::move(c)) {
        auto range = curve.Space().Range();
        cuts       = {range.x, range.y};
        lo = hi = plane.Local(Point(curve.Controls().front()));
        for (auto p : curve.Controls()) {
            auto uv = plane.Local(Point(p));
            lo      = glm::min(lo, uv);
            hi      = glm::max(hi, uv);
        }
    }
};

// Collinear strokes may cover part of the same edge. Split both at every
// endpoint before collapsing duplicates. Line parameters here are affine.
void SplitLines(Span& a, Span& b, const SketchPlane& plane) {
    auto         start = [&](Span& s) { return plane.Local(Point(s.curve.Controls().front())); };
    auto         end   = [&](Span& s) { return plane.Local(Point(s.curve.Controls().back())); };
    auto         p = start(a), q = start(b), u = end(a) - p, v = end(b) - q;
    const double det = Cross(u, v);
    auto         add = [](Span& s, double t) {
        if (t > 0. && t < 1.) {
            s.cuts.push_back(glm::mix(s.cuts[0], s.cuts[1], t));
        }
    };
    if (std::abs(det) > 1.e-13 * glm::length(u) * glm::length(v)) {
        double t = Cross(q - p, v) / det, r = Cross(q - p, u) / det;
        if (t >= -1.e-12 && t <= 1. + 1.e-12 && r >= -1.e-12 && r <= 1. + 1.e-12) {
            add(a, t);
            add(b, r);
        }
    } else if (std::abs(Cross(q - p, u)) <= eps * glm::length(u)) {
        for (auto x : {q, q + v}) {
            add(a, glm::dot(x - p, u) / glm::dot(u, u));
        }
        for (auto x : {p, p + u}) {
            add(b, glm::dot(x - q, v) / glm::dot(v, v));
        }
    }
}

bool Intersect(std::vector<Span>& spans, const SketchPlane& plane) {
    // Preserve the insertion order used to number faces in project history.
    std::vector<Span*> sorted;
    for (auto& s : spans) {
        sorted.push_back(&s);
    }
    std::ranges::sort(sorted, {}, [](auto s) { return s->lo.x; });
    size_t budget = 65536, cuts = 0;
    for (size_t i = 0; i < sorted.size(); ++i) {
        auto& a = *sorted[i];
        for (size_t j = i + 1; j < sorted.size(); ++j) {
            auto& b = *sorted[j];
            if (b.lo.x > a.hi.x + eps) {
                break;
            }
            if (b.lo.y > a.hi.y + eps || a.lo.y > b.hi.y + eps) {
                continue;
            }
            auto before = a.cuts.size() + b.cuts.size();
            if (a.curve.Space().Degree() == 1 && b.curve.Space().Degree() == 1) {
                SplitLines(a, b, plane);
            } else {
                if (budget < 16) {
                    return false;
                }
                budget -= 16;
                auto hits = CAD::Crossings(a.curve, b.curve, {}, 1.e-9);
                if (!hits) {
                    return false;
                }
                for (auto& hit : *hits) {
                    a.cuts.push_back(hit.parameters_.x);
                    b.cuts.push_back(hit.parameters_.y);
                }
            }
            cuts += a.cuts.size() + b.cuts.size() - before;
            if (!budget-- || cuts > maxSpans * 8) {
                return false;
            }
        }
    }
    return true;
}

struct Loop {
    std::vector<UV>       outline;
    std::vector<unsigned> edges;
    double                area{};
};

struct Graph {
    const SketchPlane&                                  plane;
    std::vector<UV>                                     nodes;
    std::map<std::pair<long long, long long>, unsigned> cells;
    std::set<std::pair<unsigned, unsigned>>             lines;
    std::vector<Curve>                                  arcs;
    std::vector<unsigned>                               tail;
    std::vector<std::vector<unsigned>>                  outgoing;

    unsigned Node(UV p) {
        long long x = std::llround(p.x / eps), y = std::llround(p.y / eps);
        for (int i = -1; i <= 1; ++i) {
            for (int j = -1; j <= 1; ++j) {
                auto found = cells.find({x + i, y + j});
                if (found != cells.end() && glm::distance(nodes[found->second], p) <= eps) {
                    return found->second;
                }
            }
        }
        unsigned id   = nodes.size();
        cells[{x, y}] = id;
        nodes.push_back(p);
        outgoing.emplace_back();
        return id;
    }

    bool Insert(Span& span) {
        std::ranges::sort(span.cuts);
        auto&  c     = span.curve;
        auto   range = c.Space().Range();
        double t     = range.x;
        for (double end : span.cuts) {
            if (end <= t || end > range.y) {
                continue;
            }
            auto a = c.Point(t), b = c.Point(end);
            if (!a || !b) {
                return false;
            }
            if (glm::distance(*a, *b) <= eps) {
                continue;
            }
            auto   u = Node(plane.Local(*a)), v = Node(plane.Local(*b));
            double start = t;
            t            = end;
            if (u == v) {
                continue;
            }
            bool line = c.Space().Degree() == 1;
            if (line && !lines.emplace(std::min(u, v), std::max(u, v)).second) {
                continue;
            }
            auto piece = line ? Curve::LineChecked(plane.Point(nodes[u]), plane.Point(nodes[v]))
                              : c.Segment(start, end);
            if (!piece || arcs.size() >= 2 * maxSpans) {
                return false;
            }
            auto reverse = piece->ReversedChecked();
            if (!reverse) {
                return false;
            }
            outgoing[u].push_back(arcs.size());
            outgoing[v].push_back(arcs.size() + 1);
            tail.insert(tail.end(), {u, v});
            arcs.push_back(std::move(*piece));
            arcs.push_back(std::move(*reverse));
        }
        return true;
    }

    // Keep the face on the left. An edge whose two directions belong to
    // the same walk is a bridge. Remove it before tracing the actual rings.
    std::vector<unsigned> Successors() const {
        std::vector<unsigned> next(arcs.size(), ~0u);
        for (auto& fan : outgoing) {
            for (size_t j = 0; j < fan.size(); ++j) {
                next[fan[j] ^ 1] = fan[(j + fan.size() - 1) % fan.size()];
            }
        }
        return next;
    }

    std::vector<Loop> Trace() {
        for (auto& fan : outgoing) {
            auto angle = [&](unsigned i) {
                auto p   = arcs[i].Controls();
                auto dir = plane.Local(Point(p[1])) - plane.Local(Point(p[0]));
                return std::atan2(dir.y, dir.x);
            };
            std::ranges::sort(fan, {}, [&](unsigned i) { return std::pair{angle(i), i}; });
        }
        auto                  next = Successors();
        std::vector<unsigned> walk(next.size(), ~0u);
        for (unsigned i = 0; i < next.size(); ++i) {
            if (walk[i] != ~0u) {
                continue;
            }
            for (unsigned j = i; walk[j] == ~0u; j = next[j]) {
                walk[j] = i;
            }
        }
        for (auto& fan : outgoing) {
            std::erase_if(fan, [&](unsigned i) { return walk[i] == walk[i ^ 1]; });
        }
        next = Successors();
        std::vector<Loop> loops;
        for (unsigned i = 0; i < next.size(); ++i) {
            if (next[i] == ~0u) {
                continue;
            }
            Loop loop;
            for (unsigned j = i; next[j] != ~0u; j = std::exchange(next[j], ~0u)) {
                loop.edges.push_back(j);
                loop.outline.push_back(nodes[tail[j]]);
                auto& arc = arcs[j];
                if (arc.Space().Degree() == 1) {
                    continue;
                }
                auto r = arc.Space().Range();
                for (int k = 1; k < 24; ++k) {
                    auto p = arc.Point(glm::mix(r.x, r.y, k / 24.));
                    if (!p) {
                        return {};
                    }
                    loop.outline.push_back(plane.Local(*p));
                }
            }
            auto prev = loop.outline.back();
            for (auto p : loop.outline) {
                loop.area += Cross(prev - loop.outline.front(), p - loop.outline.front());
                prev = p;
            }
            if (std::abs(loop.area) > eps * eps) {
                loops.push_back(std::move(loop));
            }
        }
        return loops;
    }

    void Fill(RegionMap& result) {
        for (size_t i = 0; i < nodes.size(); ++i) {
            if (outgoing[i].size() >= 3) {
                result.junctions_.push_back(plane.Point(nodes[i]));
            }
        }
        auto loops = Trace();
        // A clockwise walk bounds an unbounded component, or a hole of
        // the smallest containing face. It can enclose several divided cells.
        std::vector<std::vector<size_t>> holes(loops.size());
        for (auto& hole : loops) {
            if (hole.area >= 0.) {
                continue;
            }
            size_t owner = loops.size();
            double best  = 1.e300;
            auto   p     = hole.outline.front();
            for (size_t j = 0; j < loops.size(); ++j) {
                auto& outer = loops[j];
                if (outer.area <= -hole.area * (1. + 1.e-12) || outer.area >= best) {
                    continue;
                }
                bool inside = false;
                auto a      = outer.outline.back();
                for (auto b : outer.outline) {
                    if ((a.y > p.y) != (b.y > p.y) &&
                        p.x < a.x + (b.x - a.x) * (p.y - a.y) / (b.y - a.y)) {
                        inside = !inside;
                    }
                    a = b;
                }
                if (inside) {
                    owner = j;
                    best  = outer.area;
                }
            }
            if (owner < loops.size()) {
                holes[owner].push_back(&hole - loops.data());
            }
        }
        for (size_t i = 0; i < loops.size(); ++i) {
            if (loops[i].area <= 0.) {
                continue;
            }
            CurveSection                 fill;
            std::vector<Curve>           boundary;
            std::vector<std::vector<UV>> rings;
            size_t                       count = 0;
            auto                         add   = [&](const Loop& loop) {
                rings.push_back(loop.outline);
                count += loop.outline.size();
                fill.ends_.push_back(count);
                for (auto j : loop.edges) {
                    boundary.push_back(arcs[j]);
                }
            };
            add(loops[i]);
            for (auto j : holes[i]) {
                add(loops[j]);
            }
            auto mesh = CAD::TriangulatePlanar(rings);
            if (!mesh || mesh.points_.size() != count) {
                continue;
            }
            UV center{};
            for (auto p : rings.front()) {
                center += p;
            }
            center /= double(rings.front().size());
            fill.plane_ = FreePlane({plane.Point(center), plane.u_, plane.v_});
            for (auto& p : mesh.points_) {
                p -= center;
            }
            fill.outline_   = std::move(mesh.points_);
            fill.triangles_ = std::move(mesh.triangles_);
            result.fills_.push_back(std::move(fill));
            result.boundaries_.push_back(std::move(boundary));
        }
    }
};
}

std::span<const glm::dvec3> DrawingJunctions(const SurfaceModel& model) {
    if (!model.exact_ || !model.exact_->drawing_) {
        return {};
    }
    return model.exact_->drawing_->junctions_;
}

std::optional<glm::dvec2> StrokeProjection(
    const SurfaceModel& model,
    uint32_t            id,
    double              parameter,
    const SketchPlane&  plane,
    glm::dvec2          uv) {
    if (!model.exact_ || id >= model.exact_->curves_.size() ||
        !(parameter >= 0. && parameter <= 1.)) {
        return {};
    }
    const auto& c       = model.exact_->curves_[id];
    const auto  r       = c.Space().Range();
    auto        nearest = CAD::LocalCurvePoint(c, plane.Point(uv), glm::mix(r.x, r.y, parameter));
    if (!nearest || std::abs(glm::dot(nearest->point_ - plane.origin_, plane.normal_)) > eps) {
        return {};
    }
    return plane.Local(nearest->point_);
}

std::span<const CurveSection> SurfaceModel::Regions() const {
    if (!exact_ || !exact_->drawing_) {
        return {};
    }
    return exact_->drawing_->fills_;
}

void ExactGeometry::PrepareDrawing(std::span<const CurveSection> sections) {
    if (drawing_) {
        return;
    }
    auto result = std::make_shared<RegionMap>();

    struct Group {
        SketchPlane       plane;
        std::vector<Span> spans;
    };

    std::vector<Group> groups;
    size_t             total = 0;
    for (size_t i = 0; i < curves_.size(); ++i) {
        auto& c = curves_[i];
        if (c.Controls().size() > maxSpans + 3) {
            continue;
        }
        auto plane = sections.empty() ? SectionOf(i).plane_ : sections[i].plane_;
        if (!(glm::length(plane.normal_) > .999)) {
            continue;
        }
        auto onPlane = [&](auto& p) {
            return std::ranges::all_of(c.Controls(), [&](auto q) {
                return std::abs(glm::dot(Point(q) - p.origin_, p.normal_)) <= eps;
            });
        };
        if (!onPlane(plane)) {
            continue;
        }
        auto it = std::ranges::find_if(groups, [&](auto& g) {
            return glm::length(glm::cross(plane.normal_, g.plane.normal_)) < 1.e-8 &&
                   onPlane(g.plane);
        });
        if (it == groups.end()) {
            groups.push_back({plane, {}});
            it = groups.end() - 1;
        }
        auto pieces = DrawingSpans(c);
        total += pieces.size();
        if (total > maxSpans) {
            drawing_ = result;
            return;
        }
        for (auto& piece : pieces) {
            NormalizeStraightSpan(piece);
            it->spans.emplace_back(std::move(piece), it->plane);
        }
    }
    for (auto& g : groups) {
        if (g.spans.size() < 2 || !Intersect(g.spans, g.plane)) {
            continue;
        }
        Graph graph{g.plane};
        if (std::ranges::all_of(g.spans, [&](Span& s) { return graph.Insert(s); })) {
            graph.Fill(*result);
        }
    }
    drawing_ = std::move(result);
}

bool ExactGeometry::ExtrudeRegion(const SurfaceOperation& op) {
    PrepareDrawing();
    auto   id     = op.ids_.front();
    double height = op.amount_ + op.secondary_;
    if (id >= drawing_->fills_.size() || std::abs(height) < 1.e-8) {
        return false;
    }
    const auto support = drawing_->fills_[id].plane_.normal_;
    const auto normal = op.extrude_axis_.value_or(support);
    if (std::abs(glm::dot(normal, support)) < 1.e-8) return false;
    auto finish = [&](CAD::Body body) {
        if (op.extrude_wall_) body = ExtrusionWall(body, support, op.extrude_wall_);
        if (!body) return false;
        shapes_.emplace_back(std::move(body));
        return true;
    };
    const auto& plane = drawing_->fills_[id].plane_;
    const auto& profile = drawing_->boundaries_[id];
    if (glm::length(glm::cross(normal, support)) < 1.e-12) {
        if (auto disk = RoundProfile(profile, drawing_->fills_[id])) {
            if (op.extrude_draft_)
                return finish(DraftedDisk(disk->center_, disk->radius_, plane, op));
            const double sign = glm::dot(normal, support) < 0. ? -1. : 1.;
            const double low = std::min(sign * op.amount_, -sign * op.secondary_);
            auto body = CAD::Cylinder(disk->radius_, std::abs(height),
                                      {disk->center_ + low * support, plane.u_, plane.v_});
            if (body) return finish(std::move(body));
        }
    }
    if (op.extrude_draft_) return finish(DraftedSweep(profile, plane, op));
    auto curves = profile;
    if (op.secondary_ != 0.) {
        for (auto& c : curves) {
            auto                    p = c.Controls();
            std::vector<glm::dvec4> shifted(p.begin(), p.end());
            for (auto& q : shifted) {
                q -= glm::dvec4(op.secondary_ * normal * q.w, 0.);
            }
            auto moved = Curve::Adopt(CAD::Basis(c.Space()), std::move(shifted));
            if (!moved) {
                return false;
            }
            c = std::move(*moved);
        }
    }
    return finish(CAD::Extrude(curves, height * normal));
}
}
