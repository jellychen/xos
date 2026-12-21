/**
 * @file loft.cc
 * @brief Constructs closed section skins and single-vertex poles with shared spatial edges.
 * @details C++20 adaptation of SolidCore geometry. See solid/NOTICE.
 */

#include "loft.h"
#include "loft-section.h"
#include "skin.h"

#include <algorithm>
#include <cmath>
#include <numbers>
#include <numeric>
#include <glm/geometric.hpp>

namespace XOS::TS::Solid {
namespace {
using Station                        = Detail::LoftSection;
using Point                          = glm::dvec3;
using Control                        = glm::dvec4;
constexpr std::size_t kControlBudget = 1u << 20;

/**
 * @brief Reads the exact start of a positive clamped span.
 * @param curve Normalized boundary span.
 * @return Start in model coordinates.
 */
Point Start(const Curve& curve) {
    const auto p = curve.Controls().front();
    return Point(p) / p.w;
}

/**
 * @brief Builds outward directed cap loops from the same indices as the walls.
 * @param station Placed section with rings oriented along the sweep.
 * @param ids Shared shell indices.
 * @param reverse Reverse the starting cap including its holes.
 * @param face Destination planar or trimmed face.
 */
void Cap(const Station& station, std::span<const unsigned> ids, bool reverse, auto& face) {
    const auto& breaks = station.cap_.offsets_;
    for (std::size_t l = 1; l < breaks.size(); ++l) {
        auto& loop = l == 1 ? face.outer_ : face.holes_.emplace_back();
        loop.assign(ids.begin() + breaks[l - 1], ids.begin() + breaks[l]);
        if (reverse) {
            std::reverse(loop.begin(), loop.end());
        }
    }
}

/**
 * @brief Constructs a polyhedral loft including wedges with a shared cap edge.
 * @param first Initial section of lines.
 * @param last Terminal polygon, null for a pointed end.
 * @param apex Single terminal vertex when last is null.
 * @return Oriented polyhedron, or failure if a wall is skew or the shell is invalid.
 */
Body Flat(const Station& first, const Station* last, Point apex) {
    const auto         n = unsigned(first.curves_.size());
    std::vector<Point> points;
    points.reserve(2 * n);
    for (const auto& c : first.curves_) {
        points.push_back(Start(c));
    }
    std::vector<unsigned> bottom(n), top(n, n);
    std::iota(bottom.begin(), bottom.end(), 0u);
    std::vector<PlanarFace> faces(last ? 2 : 1);
    faces.reserve(n + 2);
    Cap(first, bottom, true, faces[0]);
    if (last) {
        for (unsigned i = 0; i < n; ++i) {
            const auto p = Start(last->curves_[i]);
            if (p == points[i]) {
                top[i] = i;
            } else {
                top[i] = unsigned(points.size());
                points.push_back(p);
            }
        }
        Cap(*last, top, false, faces[1]);
    } else {
        points.push_back(apex);
    }
    for (unsigned i = 0; i < n; ++i) {
        const auto j = first.cap_.next_[i];
        if (top[i] == i && top[j] == j) {
            continue;
        }
        auto& ring = faces.emplace_back().outer_;
        ring       = {i, j};
        if (top[j] != j) {
            ring.push_back(top[j]);
        }
        if (top[i] != i && top[i] != top[j]) {
            ring.push_back(top[i]);
        }
    }
    return Body::FromFaces(points, faces);
}

/**
 * @brief Fills one loop of wall patches using one interpolation system for the joined curve.
 * @details Adjacent columns share the same solved boundary control at every row.
 * The repeated closing control participates in chord length averaging.
 * @param stations Ordered sections.
 * @param loop Zero for the exterior.
 * @param degree Requested longitudinal degree.
 * @param walls One result per span of the first section.
 * @param apex End pole or null for a second cap.
 * @param parameters Optional explicit parameters including the pole.
 * @param maps Optional affine placements of one normalized section.
 * @return True if all curves are compatible and each net is valid.
 */
bool SkinLoop(
    std::span<const Station>    stations,
    unsigned                    loop,
    unsigned                    degree,
    std::span<Surface>          walls,
    const Point*                apex,
    std::span<const double>     parameters,
    std::span<const glm::dmat4> maps = {}) {
    const auto&           offsets = stations.front().cap_.offsets_;
    const auto            begin = offsets[loop], end = offsets[loop + 1];
    std::vector<unsigned> column(end - begin + 1);
    for (unsigned i = begin; i < end; ++i) {
        unsigned order = 1;
        for (const auto& station : stations) {
            order = std::max(order, station.curves_[i].Space().Degree());
        }
        column[i - begin + 1] = column[i - begin] + order;
    }
    const auto count = maps.empty() ? unsigned(stations.size()) + unsigned(apex != nullptr)
                                    : unsigned(maps.size());
    const auto width = column.back() + 1;
    if (width > kControlBudget / count) {
        return false;
    }
    std::vector<Control> grid(width * count);
    for (unsigned k = 0; k < stations.size(); ++k) {
        auto* row = grid.data() + k * width;
        for (unsigned i = begin; i < end; ++i) {
            const auto controls = stations[k].curves_[i].Controls();
            const auto start = column[i - begin], order = column[i - begin + 1] - start;
            auto*      span = row + start;
            if (controls.size() < 2 || controls.size() > order + 1) {
                return false;
            }
            const auto scale = (start ? span[0].w : 1.) / controls.front().w;
            for (unsigned j = 0; j < controls.size(); ++j) {
                span[j] = scale * controls[j];
            }

            /*
             * Exact homogeneous Bezier degree elevation keeps corresponding rows compatible.
             */
            for (auto d = unsigned(controls.size()); d <= order; ++d) {
                span[d] = span[d - 1];
                for (auto j = d - 1; j > 0; --j) {
                    const double a = double(j) / d;
                    span[j]        = a * span[j - 1] + (1. - a) * span[j];
                }
            }
        }
        if (!(std::abs(row[width - 1].w - row[0].w) < 1.e-12)) {
            return false;
        }
        row[width - 1] = row[0];
    }
    /*
     * Affine images preserve weights and span correspondence. Form
     * rows directly from the normalized inlet, avoiding one temporary
     * Curve and one loop validation per generator and station.
     */
    for (unsigned k = 1; k < maps.size(); ++k) {
        for (unsigned j = 0; j < width; ++j) {
            grid[k * width + j] = maps[k] * grid[j];
        }
    }
    if (apex) {
        for (unsigned i = 0; i < width; ++i) {
            grid[(count - 1) * width + i] = Control(*apex * grid[i].w, grid[i].w);
        }
    }
    const auto v = Detail::FitSkin(grid, count, degree, parameters);
    if (!v) {
        return false;
    }
    for (unsigned i = begin; i < end; ++i) {
        const auto start = column[i - begin], order = column[i - begin + 1] - start;
        auto       u = Basis::Uniform(order);
        if (!u) {
            return false;
        }
        Tensor net{
            {std::move(*u), *v},
            {}
        };
        net.controls_.reserve((order + 1) * count);
        for (unsigned k = 0; k < count; ++k) {
            const auto row = grid.begin() + k * width + start;
            net.controls_.insert(net.controls_.end(), row, row + order + 1);
        }
        walls[i] = Surface::Nurbs(std::move(net));
        if (!walls[i]) {
            return false;
        }
    }
    return true;
}

/**
 * @brief Assembles natural tensor boundaries with one edge per pair of incident faces.
 * @param first Starting section.
 * @param last Final section or null for a common apex.
 * @param apex Pole used only when last is null.
 * @param walls One wall per normalized span, U around and V along the loft.
 * @return Entire checked candidate, including the cap hole walls.
 */
Body Close(const Station& first, const Station* last, Point apex, std::span<const Surface> walls) {
    const auto            n = unsigned(walls.size());
    std::vector<Point>    points(last ? 2 * n : n + 1);
    std::vector<unsigned> ids(n);
    std::iota(ids.begin(), ids.end(), 0u);
    std::vector<TrimmedFace> faces(last ? 2 : 1);
    faces.reserve(n + 2);
    std::vector<CurveEdge> edges;
    edges.reserve(3 * n);
    for (unsigned k = 0; k < faces.size(); ++k) {
        const auto& station = k ? *last : first;
        auto&       cap     = faces[k];
        cap.surface_        = Surface::Plane(station.cap_.frame_);
        cap.reversed_       = !k;
        for (unsigned i = 0; i < n; ++i) {
            ids[i]         = k * n + i;
            points[ids[i]] = Start(station.curves_[i]);
        }
        Cap(station, ids, !k, cap);
    }
    if (!last) {
        points[n] = apex;
    }
    for (unsigned i = 0; i < n; ++i) {
        const auto j    = first.cap_.next_[i];
        auto&      face = faces.emplace_back();
        face.surface_   = walls[i];
        face.outer_     = {i, j, last ? n + j : n};
        if (last) {
            face.outer_.push_back(n + i);
        }
        const auto* net = std::get_if<Tensor>(walls[i].Form());
        if (!net) {
            return {};
        }
        const auto add = [&](unsigned a, unsigned b, unsigned axis, double param) {
            if (net->basis_[1 - axis].Count() == 2) {
                return true;
            }
            auto edge = walls[i].IsoCurveChecked(axis, param);
            if (!edge) {
                return false;
            }
            edges.push_back({
                {a, b},
                std::move(*edge)
            });
            return true;
        };
        if (!add(i, j, 1, 0.) || (last && !add(n + i, n + j, 1, 1.)) ||
            !add(i, last ? n + i : n, 0, 0.)) {
            return {};
        }
    }
    return Body::FromPatches(points, faces, edges);
}

/**
 * @brief Checks whether all section curves can be represented by straight edges.
 * @param section Validated station.
 * @return True if each piece has degree one.
 */
bool Polygon(const Station& section) {
    return std::ranges::all_of(
        section.curves_, [](const Curve& c) { return c.Space().Degree() == 1; });
}
}

/**
 * @brief Interpolates compatible open or closed curves in the V direction.
 * @param sections Borrowed curves sharing one clamped U basis.
 * @param degree Degree across the sections, one to three, limited by their count.
 * @return Tensor surface or an empty handle for singular interpolation.
 */
Surface LoftSurface(std::span<const Curve> sections, unsigned degree) {
    if (sections.size() < 2 || sections.size() > 4096 || degree < 1 || degree > 3) {
        return {};
    }
    const auto& u = sections.front().Space();
    if (sections.front().Controls().empty() || !u.IsClamped() ||
        u.Count() > kControlBudget / sections.size()) {
        return {};
    }
    std::vector<Control> grid;
    grid.reserve(u.Count() * sections.size());
    for (const auto& curve : sections) {
        if (curve.Space() != u ||
            std::ranges::any_of(curve.Controls(), [](auto p) { return !(p.w > 0.); })) {
            return {};
        }
        grid.insert(grid.end(), curve.Controls().begin(), curve.Controls().end());
    }
    auto v = Detail::FitSkin(grid, unsigned(sections.size()), degree);
    if (!v) {
        return {};
    }
    return Surface::Nurbs(Tensor{
        {u, std::move(*v)},
        std::move(grid)
    });
}

namespace {
/**
 * @brief Builds one skin per loop, sharing section fits across all walls of a loop.
 * @param sections Input stations with matched topology.
 * @param degree Requested spline degree.
 * @param alignCircleSeams Rephase complete parallel circles.
 * @param apex Common endpoint instead of a cap, null for a two-ended loft.
 * @param parameters Optional prescribed interpolation stations.
 * @return Certified closed boundary or failure.
 */
Body BuildLoft(
    std::span<const std::vector<Curve>> sections,
    unsigned                            degree,
    bool                                alignCircleSeams,
    const Point*                        apex,
    std::span<const double>             parameters) {
    if (sections.size() < 2 || sections.size() > 4096 || degree < 1 || degree > 3) {
        return {};
    }
    const auto start = Detail::SectionCenter(sections.front()),
               end   = apex ? std::optional<Point>(*apex) : Detail::SectionCenter(sections.back());
    if (!start || !end || *start == *end) {
        return {};
    }
    std::vector<Station> stations(sections.size());
    const auto&          first = stations.front();
    const auto&          last  = stations.back();
    std::size_t          total = 0;
    for (std::size_t i = 0; i < sections.size(); ++i) {
        const auto* previous = i && alignCircleSeams ? &stations[i - 1] : nullptr;
        if (!Detail::PrepareLoft(sections[i], *end - *start, previous, stations[i]) ||
            stations[i].cap_.offsets_ != first.cap_.offsets_) {
            return {};
        }
        for (const auto& curve : stations[i].curves_) {
            total += curve.Controls().size();
        }
        if (total > kControlBudget) {
            return {};
        }
    }
    if (apex && first.cap_.offsets_.size() != 2) {
        return {};
    }
    if (!apex && sections.size() == 2 && Polygon(first) && Polygon(last)) {
        auto result = Flat(first, &last, {});
        if (result || result.Status() != BodyStatus::INVALID_FRAME) {
            return result;
        }
    }
    std::vector<Surface> walls(first.curves_.size());
    for (unsigned l = 0; l + 1 < first.cap_.offsets_.size(); ++l) {
        if (!SkinLoop(stations, l, degree, walls, apex, parameters)) {
            return {};
        }
    }
    auto result = Close(first, apex ? nullptr : &last, apex ? *apex : Point{}, walls);
    if (result.Status() != BodyStatus::INTERSECTION || degree == 1 || stations.size() < 3) {
        return result;
    }

    /*
     * A cubic waist may have a reversed control row even when every
     * interpolated section is simple. Tighten the hulls by knot insertion
     * along the skin only, then repeat the full shell audit without changing
     * the surface, the input stations or the required clearance.
     */
    std::size_t available = kControlBudget;
    for (auto& wall : walls) {
        const auto& bases = std::get<Tensor>(*wall.Form()).basis_;
        const auto& space = bases[1];
        const auto  cost  = (space.Count() + space.Degree()) * bases[0].Count();
        if (space.Count() + space.Degree() > 4096 || cost > available) {
            return result;
        }
        available -= cost;
        const auto multiplicity = std::ranges::count(space.Knots(), .5);
        const auto order        = space.Degree();
        for (unsigned i = unsigned(multiplicity); i < order; ++i) {
            wall = wall.Insert(1, .5);
            if (!wall) {
                return result;
            }
        }
    }
    return Close(first, apex ? nullptr : &last, apex ? *apex : Point{}, walls);
}
}

/**
 * @brief Fits absolute affine images of one validated section in a single control grid.
 * @param first Oriented and normalized source profile.
 * @param maps Ordered section placements beginning at identity.
 * @return Checked capped solid or failure.
 */
Body Detail::MappedSkin(const LoftSection& first, std::span<const glm::dmat4> maps) {
    if (maps.size() < 2 || maps.size() > 4096 || maps.front() != glm::dmat4(1.)) {
        return {};
    }
    const auto& m = maps.back();
    LoftSection end;
    end.cap_.offsets_ = first.cap_.offsets_;
    end.curves_.reserve(first.curves_.size());
    std::vector<Control> controls;
    std::size_t          available = kControlBudget / maps.size();
    for (const auto& edge : first.curves_) {
        if (edge.Controls().size() > available) {
            return {};
        }
        available -= edge.Controls().size();
        controls.clear();
        for (const auto p : edge.Controls()) {
            controls.push_back(m * p);
        }
        auto next = Curve::Create(edge.Space(), controls);
        if (!next) {
            return {};
        }
        end.curves_.push_back(std::move(*next));
    }
    const auto& inlet  = first.cap_.frame_;
    auto&       outlet = end.cap_.frame_;
    outlet.origin_     = Point(m * Control(inlet.origin_, 1.));
    outlet.du_         = glm::normalize(glm::dmat3(m) * inlet.du_);
    const auto v       = glm::dmat3(m) * inlet.dv_;
    outlet.dv_         = glm::normalize(v - glm::dot(v, outlet.du_) * outlet.du_);
    std::vector<Surface> walls(first.curves_.size());
    for (unsigned loop = 0; loop + 1 < first.cap_.offsets_.size(); ++loop) {
        if (!SkinLoop(std::span(&first, 1), loop, 3, walls, nullptr, {}, maps)) {
            return {};
        }
    }
    return Close(first, &end, {}, walls);
}

/**
 * @brief Connects planar curve chains into one capped solid.
 * @details Start each loop at the corresponding landmark. Give the exterior first
 * and the same ordered holes at every section. All inputs are borrowed for the call.
 * @param sections Two or more sections with matching span counts per loop.
 * @param degree Longitudinal degree from one to three, limited by section count.
 * @param alignCircleSeams Align complete parallel circles to the preceding seam.
 * @return Validated body or failure when a wall cannot be certified.
 */
Body Loft(std::span<const std::vector<Curve>> sections, unsigned degree, bool alignCircleSeams) {
    return BuildLoft(sections, degree, alignCircleSeams, nullptr, {});
}

/**
 * @brief Closes a sequence of planar sections at an explicitly parameterized point.
 * @param sections Two or more matching closed chains without holes.
 * @param apex Final world-space pole off the first section plane.
 * @param parameters Strictly increasing stations from zero through one, including the pole.
 * @return Validated loft with a single vertex at the tip, or failure.
 */
Body LoftToPoint(
    std::span<const std::vector<Curve>> sections,
    const Point&                        apex,
    std::span<const double>             parameters) {
    if (sections.size() >= 4096 || parameters.size() != sections.size() + 1) {
        return {};
    }
    return BuildLoft(sections, 3, false, &apex, parameters);
}

/**
 * @brief Interpolates corresponding vertices of polygonal regions, including holes.
 * @param sections Borrowed sketch sequence, first vertex of each loop sets the seam.
 * @param degree Requested degree from one to three.
 * @return Closed solid or a failure handle.
 */
Body Loft(std::span<const Region> sections, unsigned degree) {
    if (sections.size() < 2 || sections.size() > 4096 || degree < 1 || degree > 3) {
        return {};
    }
    std::vector<std::vector<Curve>> curves(sections.size());
    std::size_t                     total = 0;
    for (std::size_t i = 0; i < sections.size(); ++i) {
        if (!Detail::SketchLines(sections[i], curves[i])) {
            return {};
        }
        total += curves[i].size();
        if (total > kControlBudget / 2) {
            return {};
        }
    }
    return Loft(curves, degree);
}

/**
 * @brief Closes a single profile at an isolated pole.
 * @param section Borrowed planar chain without holes.
 * @param apex World point off the profile plane.
 * @param tangent Use quarter-ellipse meridians ending tangent to the apex plane.
 * @return Validated single shell or failure.
 */
Body LoftToPoint(std::span<const Curve> section, const Point& apex, bool tangent) {
    const auto center = Detail::SectionCenter(section);
    Station    base;
    if (!center || !Detail::PrepareLoft(section, apex - *center, nullptr, base) ||
        base.cap_.offsets_.size() != 2) {
        return {};
    }
    const auto n      = base.cap_.normal_;
    const auto height = glm::dot(n, apex - base.cap_.frame_.origin_);
    if (!(height > base.cap_.epsilon_ && std::isfinite(height))) {
        return {};
    }
    if (!tangent && Polygon(base)) {
        return Flat(base, nullptr, apex);
    }
    const auto           v = Basis::Uniform(tangent ? 2 : 1);
    std::vector<Surface> walls;
    walls.reserve(base.curves_.size());
    for (const auto& curve : base.curves_) {
        const auto row = curve.Controls();
        auto       u   = Basis::Uniform(curve.Space().Degree());
        if (!u || !v) {
            return {};
        }
        Tensor net{
            {std::move(*u), *v},
            {}
        };
        net.controls_.reserve(row.size() * v->Count());
        net.controls_.insert(net.controls_.end(), row.begin(), row.end());
        if (tangent) {
            for (const auto p : row) {
                net.controls_.push_back((p + Control(p.w * height * n, 0.)) / std::numbers::sqrt2);
            }
        }
        for (const auto p : row) {
            net.controls_.emplace_back(p.w * apex, p.w);
        }
        walls.push_back(Surface::Nurbs(std::move(net)));
        if (!walls.back()) {
            return {};
        }
    }
    return Close(base, nullptr, apex, walls);
}

/**
 * @brief Makes a pointed or domed solid from a polygonal sketch without holes.
 * @param section Borrowed base region.
 * @param apex World point off its plane.
 * @param tangent Select a tangent dome instead of straight rulings.
 * @return Validated single shell or failure.
 */
Body LoftToPoint(const Region& section, const Point& apex, bool tangent) {
    std::vector<Curve> lines;
    return Detail::SketchLines(section, lines) ? LoftToPoint(lines, apex, tangent) : Body{};
}

}
