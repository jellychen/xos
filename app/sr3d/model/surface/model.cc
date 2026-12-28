/** @file model.cc
 * @brief Translate exact kernel snapshots to centered Nerion buffers without losing topology.
 */
#include "exact.h"
#include "extrusion.h"
#include "components/nerion/asset/surface/surface-loader.h"
#include "components/nerion/scene/geometry.h"
#include "solid/held/held-kernel.h"
#include "solid/topo/round-profile.h"
#include <algorithm>
#include <cctype>
#include <cmath>
#include <glm/geometric.hpp>
#include <glm/gtc/matrix_transform.hpp>
#include <glm/common.hpp>

namespace XOS::Sr3d::Detail {
namespace {
using Point = glm::dvec3;

// A uniform tessellation grid can miss a fold at a non-dyadic knot. Emit each
// planar strip of a translated degree-one profile with its own sharp normal.
bool LinearStrips(const CAD::Surface& surface, CAD::DisplayMesh& mesh) {
    const auto* net = surface.ControlNet();
    if (!net || net->basis_[0].Degree() != 1 || net->basis_[1].Degree() != 1 ||
        net->basis_[1].Count() != 2 || !net->basis_[0].IsClamped() || !net->basis_[1].IsClamped()) {
        return false;
    }
    const size_t n     = net->basis_[0].Count();
    auto         point = [&](size_t i) {
        const auto p = net->controls_[i];
        return Point(p) / p.w;
    };
    auto delta = point(n) - point(0);
    for (size_t i = 1; i < n; ++i) {
        if (glm::length(point(n + i) - point(i) - delta) > 1.e-9 ||
            glm::length(glm::cross(point(i) - point(i - 1), delta)) < 1.e-12) {
            return false;
        }
    }
    for (size_t i = 1; i < n; ++i) {
        const auto     normal = glm::normalize(glm::cross(point(i) - point(i - 1), delta));
        const uint32_t base   = mesh.positions_.size();
        mesh.positions_.insert(
            mesh.positions_.end(), {point(i - 1), point(i), point(i + n), point(i + n - 1)});
        mesh.normals_.insert(mesh.normals_.end(), 4, normal);
        mesh.triangles_.emplace_back(base, base + 1, base + 2);
        mesh.triangles_.emplace_back(base, base + 2, base + 3);
    }
    mesh.triangle_faces_.resize(mesh.triangles_.size());
    return true;
}

/** @brief Use native display plans for shared boundaries and preserve exact edge numbering. */
bool BodyDisplay(const CAD::Body& body, CAD::DisplayMesh& mesh, SurfacePiece& piece) {
    piece.faces_  = body.Counts().faces_;
    piece.volume_ = body.Volume();
    piece.center_ = body.Centroid();
    for (uint32_t i = 0; i < piece.faces_; ++i) {
        piece.planes_.push_back(FacePlane(body, i));
        piece.areas_.push_back(body.FaceArea(i).value_or(0));
    }
    if (auto held = CAD::HeldKernel::Hold(body)) {
        if (auto plan = held->DisplayPlan(.02)) {
            if (auto evaluated = plan->Evaluate()) {
                mesh = std::move(*evaluated);
            }
        }
    }
    if (mesh.triangles_.empty()) {
        auto render = body.Triangulate();
        if (!render) {
            return false;
        }
        for (auto p : render.positions_) {
            mesh.positions_.push_back(Point(p) + render.origin_);
        }
        mesh.normals_.assign(render.normals_.begin(), render.normals_.end());
        mesh.triangles_      = std::move(render.triangles_);
        mesh.triangle_faces_ = std::move(render.triangle_faces_);
        if (mesh.triangle_faces_.empty()) {
            auto ids = body.TriangleFaces();
            mesh.triangle_faces_.assign(ids.begin(), ids.end());
        }
    }
    return mesh.triangles_.size() == mesh.triangle_faces_.size();
}

// A cylinder is often imported as a pair of bounded half walls. Their
// shared generator is not a crease. Preserve distinct plane-to-wall joins.
bool CylinderJoin(const CAD::Body& body, SurfacePiece& piece, uint32_t id, glm::uvec2 faces) {
    const auto& shell = body.Shell();
    if (!shell.geometry_) {
        return false;
    }
    const auto& surfaces = shell.geometry_->surfaces_;
    auto        a        = surfaces[faces.x].CylinderSupport();
    auto        b        = surfaces[faces.y].CylinderSupport();
    if (a && b) {
        return std::abs(a->radius_ - b->radius_) < 1.e-9 &&
               glm::length(glm::cross(a->z_, b->z_)) < 1.e-10 &&
               glm::length(glm::cross(a->z_, a->origin_ - b->origin_)) < 1.e-9;
    }
    if (a || b) {
        const auto* wall  = a ? a : b;
        auto        plane = std::get_if<CAD::PlaneForm>(surfaces[a ? faces.y : faces.x].Form());
        if (plane) {
            const auto n = glm::normalize(glm::cross(plane->du_, plane->dv_));
            const auto d = std::abs(glm::dot(plane->origin_ - wall->origin_, n));
            if (std::abs(glm::dot(wall->z_, n)) < 1.e-10 && std::abs(d - wall->radius_) < 1.e-9) {
                piece.tangent_joins_.push_back(id);
            }
        }
    }
    return false;
}

/** @brief Evaluate edge curves separately so tessellation diagonals can never be picked. */
void Features(const Shape& shape, SurfacePiece& piece, Point origin) {
    if (auto body = std::get_if<CAD::Body>(&shape)) {
        for (auto p : body->Shell().vertices_) {
            piece.points_.emplace_back(p - origin);
        }
        piece.edges_.resize(body->Counts().edges_);
        const bool round = CAD::Detail::ReadCompleteRoundProfile(*body).has_value();
        for (size_t i = 0; i < piece.edges_.size(); ++i) {
            // Keep the native index but don't expose the join between charts
            // as a physical edge for picking, snapping or tangent propagation.
            if (round && CAD::Detail::RoundRim(*body, i) >= 4) {
                continue;
            }
            if (auto faces = body->EdgeFaces(i); faces && faces->x == faces->y) {
                continue;
            }
            auto edge = body->EdgeCurve(i);
            if (!edge) {
                continue;
            }
            if (edge->Kind() == CAD::EdgeKind::LINE) {
                if (auto faces = body->EdgeFaces(i);
                    faces && CylinderJoin(*body, piece, i, *faces)) {
                    continue;
                }
            }
            const auto range = edge->Interval();
            const int  n     = edge->Kind() == CAD::EdgeKind::LINE ? 1 : 96;
            for (int j = 0; j <= n; ++j) {
                auto p = edge->Point(std::lerp(range.x, range.y, double(j) / n));
                if (!p) {
                    piece.edges_[i].clear();
                    break;
                }
                piece.edges_[i].emplace_back(*p - origin);
            }
        }
    } else if (auto patch = std::get_if<CAD::Surface>(&shape)) {
        if (const auto* net = patch->ControlNet()) {
            piece.columns_ = net->basis_[0].Count();
            for (auto p : net->controls_) {
                piece.points_.emplace_back(Point(p) / p.w - origin);
            }
        }
    }
}

SurfaceVersion Display(std::shared_ptr<SurfaceModel> model, ExactGeometry& exact, bool initial) {
    std::vector<Point>          positions;
    std::vector<Nerion::Vertex> vertices;
    auto                        cage = std::make_shared<Cage>();
    Point                       low(1.e300), high(-1.e300);
    for (const auto& shape : model->exact_->shapes_) {
        auto& piece  = model->pieces_.emplace_back();
        piece.first_ = cage->corners_.size() / 3;
        CAD::DisplayMesh mesh;
        if (auto body = std::get_if<CAD::Body>(&shape)) {
            if (!BodyDisplay(*body, mesh, piece)) {
                return {};
            }
        } else {
            auto patch   = std::get_if<CAD::Surface>(&shape);
            piece.kind_  = patch ? SurfaceKind::PATCH : SurfaceKind::DISK;
            piece.faces_ = 1;
            if (!patch || !LinearStrips(*patch, mesh)) {
                auto render = patch ? patch->Triangulate(.02)
                                    : std::get<CAD::CircularSheet>(shape).Triangulate(.02);
                if (!render) {
                    return {};
                }
                for (auto p : render.positions_) {
                    mesh.positions_.push_back(Point(p) + render.origin_);
                }
                mesh.normals_.assign(render.normals_.begin(), render.normals_.end());
                mesh.triangles_ = std::move(render.triangles_);
                mesh.triangle_faces_.resize(mesh.triangles_.size());
            }
        }
        if (mesh.triangles_.empty() || mesh.positions_.size() != mesh.normals_.size() ||
            positions.size() + mesh.positions_.size() > 20000000 ||
            piece.first_ + mesh.triangles_.size() > 33000000) {
            return {};
        }
        if (auto disk = std::get_if<CAD::CircularSheet>(&shape)) {
            piece.center_ = disk->plane_.origin_;
        } else if (piece.kind_ == SurfaceKind::PATCH) {
            Point minPoint(1.e300), maxPoint(-1.e300);
            for (const auto& p : mesh.positions_) {
                minPoint = glm::min(minPoint, p);
                maxPoint = glm::max(maxPoint, p);
            }
            piece.center_ = (minPoint + maxPoint) * .5;
        }
        const uint32_t base = positions.size();
        for (size_t i = 0; i < mesh.positions_.size(); ++i) {
            const auto p = mesh.positions_[i], n = mesh.normals_[i];
            if (!std::isfinite(glm::length(p)) || !std::isfinite(glm::length(n))) {
                return {};
            }
            piece.reach_ = glm::max(piece.reach_, glm::abs(p - piece.center_));
            low  = glm::min(low, p);
            high = glm::max(high, p);
            positions.push_back(p);
            vertices.emplace_back().normal_ = {float(n.x), float(n.y), float(n.z)};
        }
        for (auto t : mesh.triangles_) {
            if (std::max({t.x, t.y, t.z}) >= mesh.positions_.size()) {
                return {};
            }
            cage->corners_.insert(cage->corners_.end(), {base + t.x, base + t.y, base + t.z});
            cage->offsets_.push_back(cage->corners_.size());
        }
        if (std::ranges::any_of(mesh.triangle_faces_, [&](auto f) { return f >= piece.faces_; })) {
            return {};
        }
        piece.triangle_faces_ = std::move(mesh.triangle_faces_);
    }
    // A standalone drawing has no tessellated faces. Keep its sampled
    // vertices in double precision until we have chosen the local pivot.
    const bool wires = positions.empty();
    std::vector<uint32_t> segments;
    if (initial && !wires) model->origin_ = (low + high) * .5;
    size_t samples = 0;
    for (const auto& curve : model->exact_->curves_) {
        model->sections_.push_back(model->exact_->SectionOf(model->sections_.size()));
        auto& line  = model->curves_.emplace_back();
        auto  range = curve.Space().Range();
        // Keep a uniform parameterization for picking and include every corner
        // of the degree-one uniform splines produced by the line tool.
        size_t n = std::clamp<size_t>(curve.Controls().size() * 16, 128, 4096);
        if (curve.Space().Degree() == 1) {
            const size_t spans   = curve.Controls().size() - 1;
            auto         knots   = curve.Space().Knots();
            bool         uniform = true;
            for (size_t j = 1; j < spans; ++j) {
                if (std::abs(knots[j + 1] - glm::mix(range.x, range.y, double(j) / spans)) >
                    1.e-12) {
                    uniform = false;
                    break;
                }
            }
            if (uniform) {
                n = spans;
            }
        }
        if ((samples += n + 1) > 2000000) {
            return {};
        }
        if (wires) line.resize(n + 1);
        for (size_t i = 0; i <= n; ++i) {
            auto point = curve.Point(glm::mix(range.x, range.y, double(i) / n));
            if (!point) {
                return {};
            }
            if (!std::isfinite(glm::length(*point))) return {};
            if (wires) {
                low = glm::min(low, *point);
                high = glm::max(high, *point);
                if (i) {
                    segments.push_back(positions.size() - 1);
                    segments.push_back(positions.size());
                }
                positions.push_back(*point);
            } else {
                line.push_back(*point - model->origin_);
            }
        }
    }
    if (positions.empty()) {
        return {};
    }
    if (wires) {
        if (initial) model->origin_ = (low + high) * .5;
        if (!(glm::length(high - low) > 1.e-9)) return {};
        vertices.resize(positions.size());
    }
    for (size_t i = 0; i < positions.size(); ++i) {
        const glm::vec3 p(positions[i] - model->origin_);
        if (!std::isfinite(glm::length(p))) {
            return {};
        }
        vertices[i].position_ = {p.x, p.y, p.z};
        cage->points_.push_back(p);
    }
    for (size_t i = 0; i < model->pieces_.size(); ++i) {
        model->pieces_[i].center_ -= model->origin_;
        Features(model->exact_->shapes_[i], model->pieces_[i], model->origin_);
    }
    if (wires) {
        auto first = cage->points_.begin();
        for (auto& line : model->curves_) {
            std::copy_n(first, line.size(), line.begin());
            first += line.size();
        }
    }
    exact.PrepareDrawing(model->sections_);
    auto version      = std::make_shared<MeshVersion>();
    if (wires) {
        version->display_ = std::make_shared<Nerion::Geometry>(
            Nerion::PrimitiveTopology::LINE_SEGMENTS, std::move(vertices), std::move(segments));
    } else {
        version->display_ = std::make_shared<Nerion::Geometry>(std::move(vertices), cage->corners_);
    }
    // One material draws the full committed model. During a keep-tools
    // preview the dashboard enables only slot 0 so the tool does not occlude
    // the cut. This shares the final vertex and index buffers with the preview.
    if (!model->history_.empty() && model->history_.back().keep_) {
        uint32_t first = 0;
        for (auto id : model->history_.back().RetainedTools()) {
            const auto&    piece = model->pieces_.at(id);
            const uint32_t start = 3 * piece.first_;
            const uint32_t count = 3 * piece.triangle_faces_.size();
            if (first < start) {
                version->display_->AddGroup(first, start - first, 0);
            }
            version->display_->AddGroup(start, count, 1);
            first = start + count;
        }
        if (first < cage->corners_.size()) {
            version->display_->AddGroup(first, cage->corners_.size() - first, 0);
        }
    }
    version->cage_   = std::move(cage);
    version->smooth_ = true;
    version->center_ = (low + high) * .5 - model->origin_;
    for (int i = 0; i < 3; ++i) {
        version->size_[i] = high[i] - low[i];
    }
    version->surface_ = std::move(model);
    return version;
}
}

SurfaceVersion NewSurface() {
    std::string step;
    if (!CAD::SaveGeometry(CAD::Box(Point(40.), Point(-20.)), CAD::GeometryFormat::STEP, step)) {
        return {};
    }
    return ReadSurface(std::move(step));
}

bool WriteSurface(const SurfaceModel& model, const std::filesystem::path& path, SurfaceExport scope) {
    if (!model.exact_) {
        return false;
    }
    CAD::Geometry document;
    if (scope != SurfaceExport::PARTS) document.curves_ = model.exact_->curves_;
    for (const auto& shape : model.exact_->shapes_) {
        if (auto body = std::get_if<CAD::Body>(&shape)) {
            if (scope != SurfaceExport::FREE) document.bodies_.push_back(*body);
        } else if (auto patch = std::get_if<CAD::Surface>(&shape)) {
            if (scope != SurfaceExport::PARTS) document.surfaces_.push_back(*patch);
        } else if (scope != SurfaceExport::FREE) {
            document.circular_sheets_.push_back(std::get<CAD::CircularSheet>(shape));
        }
    }
    if (document.curves_.empty() && document.bodies_.size() == 1 &&
        model.exact_->shapes_.size() == 1) {
        return CAD::SaveGeometryFile(document.bodies_.front(), path);
    }
    return CAD::SaveGeometryFile(document, path);
}

bool PolygonStep(std::string_view bytes) {
    bool polygon = false;
    while (!bytes.empty()) {
        if (bytes.front() == '\'') {
            bytes.remove_prefix(1);
            const auto end = bytes.find('\'');
            if (end == bytes.npos) {
                return false;
            }
            bytes.remove_prefix(end + 1);
        } else if (bytes.starts_with("/*")) {
            auto end = bytes.find("*/");
            if (end == bytes.npos) {
                return false;
            }
            bytes.remove_prefix(end + 2);
        } else if (std::isalpha(static_cast<unsigned char>(bytes.front()))) {
            const auto end = bytes.find_first_not_of(
                "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz_0123456789");
            std::string token(bytes.substr(0, std::min<size_t>(end, 64)));
            for (auto& c : token) {
                c = std::toupper(static_cast<unsigned char>(c));
            }
            if (token == "ADVANCED_FACE" || token == "FACE_SURFACE" || token == "EDGE_CURVE" ||
                token.starts_with("B_SPLINE_SURFACE") || token == "SHELL_BASED_SURFACE_MODEL" ||
                token == "MANIFOLD_SOLID_BREP") {
                return false;
            }
            polygon |= token == "TRIANGULATED_FACE_SET" || token == "TRIANGULATED_FACE" ||
                       token == "POLY_LOOP";
            bytes.remove_prefix(std::min(end, bytes.size()));
        } else {
            bytes.remove_prefix(1);
        }
    }
    return polygon;
}

SurfaceVersion ReadSurface(std::string bytes, std::span<const SurfaceOperation> edits) {
    try {
#ifdef NXR_DISABLE_CAD
        const auto data = CAD::LoadGeometry(bytes);
#else
        auto decoded = Nerion::SurfaceLoader::Decode(bytes);
        if (!decoded) {
            return {};
        }
        const auto& data = *decoded;
#endif
        if (!data || edits.size() > 4096) {
            return {};
        }
        auto exact     = std::make_shared<ExactGeometry>();
        exact->curves_ = data.curves_;
        exact->curve_normals_.resize(data.curves_.size(), Point(0.));
        for (const auto& placement : data.Instances()) {
            auto body = data.bodies_.at(placement.body_);
            if (placement.transform_ != glm::dmat4(1.)) {
                auto held = CAD::HeldKernel::Hold(body);
                if (!held) {
                    return {};
                }
                auto moved = held->Transformed(placement.transform_);
                if (!moved) {
                    return {};
                }
                body = moved->Native();
            }
            exact->shapes_.emplace_back(body);
        }
        if (!data.bodies_.empty() && exact->shapes_.empty()) {
            return {};
        }
        for (auto patch : data.surfaces_) {
            if (!patch.ControlNet()) {
                patch = patch.ToNurbs();
            }
            if (!patch) {
                return {};
            }
            exact->shapes_.emplace_back(std::move(patch));
        }
        for (auto& disk : data.circular_sheets_) {
            exact->shapes_.emplace_back(disk);
        }
        auto model     = std::make_shared<SurfaceModel>();
        model->source_ = std::make_shared<const std::string>(std::move(bytes));
        model->exact_  = exact;
        auto initial   = Display(model, *exact, true);
        exact->origin_ = model->origin_;
        if (!initial || edits.empty()) {
            return initial;
        }
        // Rebuild only the final display, preserving the original file pivot across edits.
        auto restored     = std::make_shared<SurfaceModel>();
        restored->origin_ = model->origin_;
        restored->source_ = model->source_;
        for (const auto& op : edits) {
            if (!exact->Apply(op, true)) {
                return {};
            }
        }
        restored->exact_ = exact;
        restored->history_.assign(edits.begin(), edits.end());
        return Display(restored, *exact, false);
    } catch (const std::exception&) {
        return {};
    }
}

std::optional<glm::dvec3> ToolPivot(const SurfaceModel& source, const SurfaceOperation& op) {
    if (!source.exact_ || !op.Boolean() || !op.targets_ || op.ids_.size() <= op.targets_) {
        return {};
    }
    Point pivot(0.);
    for (size_t i = op.targets_; i < op.ids_.size(); ++i) {
        const auto id = op.ids_[i];
        if (id >= source.exact_->shapes_.size()) {
            return {};
        }
        const auto body = std::get_if<CAD::Body>(&source.exact_->shapes_[id]);
        if (!body) {
            return {};
        }
        pivot += body->Centroid();
    }
    return pivot / double(op.ids_.size() - op.targets_);
}

SurfaceVersion
PlaceTools(const SurfaceVersion& source, const SurfaceOperation& op, const ToolMotion& motion) {
    using Tool      = SurfaceTool;
    const auto kind = motion.kind_;
    if (!source || !source->surface_ || motion.axis_ < 0 || motion.axis_ > 2 ||
        !(std::abs(motion.value_) <= 1.e6) || (kind == Tool::SCALE && motion.value_ <= 0.) ||
        (kind != Tool::MOVE && kind != Tool::ROTATE && kind != Tool::SCALE)) {
        return {};
    }
    try {
        const auto& model = *source->surface_;
        auto        pivot = ToolPivot(model, op);
        if (!pivot) {
            return {};
        }
        if (motion.Identity()) {
            return source;
        }
        auto exact     = std::make_shared<ExactGeometry>(*model.exact_);
        auto next      = std::make_shared<SurfaceModel>();
        next->origin_  = model.origin_;
        next->source_  = model.source_;
        next->history_ = model.history_;
        next->exact_   = exact;
        Point axis(0.);
        axis[motion.axis_] = 1.;
        for (size_t i = op.targets_; i < op.ids_.size(); ++i) {
            const auto id     = op.ids_[i];
            const auto offset = std::get<CAD::Body>(exact->shapes_[id]).Centroid() - *pivot;
            auto       apply  = [&](Tool tool, int direction, double value) {
                SurfaceOperation edit{tool, SurfaceDomain::BODY, id, {id}, direction, value};
                if (next->history_.size() >= 4095 || !exact->Apply(edit)) {
                    return false;
                }
                next->history_.push_back(std::move(edit));
                return true;
            };
            if (!apply(kind, motion.axis_, motion.value_)) {
                return {};
            }
            // Body edits use each centroid. Restore the relative positions of
            // the tools about their shared pivot without retessellating per axis.
            if (kind != Tool::MOVE && op.ids_.size() - op.targets_ > 1) {
                const auto linear = kind == Tool::SCALE
                                        ? glm::dmat3(motion.value_)
                                        : glm::dmat3(glm::rotate(
                                              glm::dmat4(1.), glm::radians(motion.value_), axis));
                const auto shift  = linear * offset - offset;
                for (int k = 0; k < 3; ++k) {
                    if (std::abs(shift[k]) > 1.e-10 && !apply(Tool::MOVE, k, shift[k])) {
                        return {};
                    }
                }
            }
        }
        return Display(next, *exact, false);
    } catch (const std::exception&) {
        return {};
    }
}

SurfaceVersion ExtrudeRegions(
    const SurfaceModel&     source,
    const SurfaceOperation& op,
    const RegionExtrusion&  options) {
    try {
        const bool multi = op.FaceExtrude() && op.ids_.size() > 1;
        if (!source.exact_ || !op.SolidExtrude() ||
            op.tool_ != SurfaceTool::EXTRUDE || op.ids_.empty() ||
            source.history_.size() + op.ids_.size() + multi + options.Combining() > 4096 ||
            options.mode_ < ExtrudeMode::NEW_BODY || options.mode_ > ExtrudeMode::SLICE) {
            return {};
        }
        const auto first = source.exact_->shapes_.size();
        if (options.Combining() &&
            (options.targets_.empty() || std::ranges::any_of(options.targets_, [&](auto i) {
                 return i >= first || !std::holds_alternative<CAD::Body>(source.exact_->shapes_[i]);
             }))) {
            return {};
        }
        const auto        regions = source.Regions();
        if (op.FaceExtrude() && op.piece_ >= source.pieces_.size()) return {};
        std::vector<bool> used(op.FaceExtrude() ? source.pieces_[op.piece_].faces_ : regions.size());
        for (auto id : op.ids_) {
            if (id >= used.size() || used[id] ||
                (!op.FaceExtrude() && !CompatibleRegions(regions, op.ids_.front(), id))) {
                return {};
            }
            used[id] = true;
        }
        // Validate and apply the whole batch on one copy. Tessellate only after
        // the last cut succeeds, never publish a partially extruded assembly.
        auto exact     = std::make_shared<ExactGeometry>(*source.exact_);
        auto next      = std::make_shared<SurfaceModel>();
        next->source_  = source.source_;
        next->origin_  = source.origin_;
        next->history_ = source.history_;
        auto one       = op;
        if (multi) {
            one.extrude_axis_ = FaceSweepAxis(source, op, options.individual_);
            if (!one.extrude_axis_) return {};
        }
        one.ids_.resize(1);
        for (auto id : op.ids_) {
            one.ids_.front() = id;
            if (!exact->Apply(one)) {
                return {};
            }
            next->history_.push_back(one);
        }
        if (multi) {
            // Join touching sweeps before applying the target operation. Disjoint
            // components stay separate and are all used as tools.
            RegionExtrusion join{ExtrudeMode::UNION, {uint32_t(first)}};
            auto combine = join.Boolean(first + 1, op.ids_.size() - 1);
            if (!exact->Apply(combine)) return {};
            next->history_.push_back(std::move(combine));
        }
        if (options.Combining()) {
            auto boolean = options.Boolean(first, exact->shapes_.size() - first);
            if (!exact->Apply(boolean)) {
                return {};
            }
            next->history_.push_back(std::move(boolean));
        }
        next->exact_ = exact;
        return Display(next, *exact, false);
    } catch (const std::exception&) {
        return {};
    }
}

SurfaceVersion EditSurface(const SurfaceModel& source, const SurfaceOperation& op) {
    if (op.SolidExtrude() && op.ids_.size() > 1) {
        return ExtrudeRegions(source, op, {});
    }
    try {
        if (!source.exact_ || source.history_.size() >= 4096) {
            return {};
        }
        auto exact = std::make_shared<ExactGeometry>(*source.exact_);
        if (!exact->Apply(op)) {
            return {};
        }
        auto next      = std::make_shared<SurfaceModel>();
        next->source_  = source.source_;
        next->origin_  = source.origin_;
        next->history_ = source.history_;
        next->history_.push_back(op);
        next->exact_ = exact;
        return Display(next, *exact, false);
    } catch (const std::exception&) {
        return {};
    }
}
}
