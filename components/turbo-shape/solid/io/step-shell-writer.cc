/**
 * @file step-shell-writer.cc
 * @brief Writes manifold STEP bodies with explicit shared edges and native face supports.
 * @details C++20 adaptation of SolidCore geometry. See solid/NOTICE.
 */

#include "step-contact.h"
#include "text.h"

#include "solid/surface/cylinder.h"
#include "solid/surface/revolved-patch.h"
#include "solid/topo/periodic-turn.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <glm/geometric.hpp>

namespace XOS::TS::Solid {

namespace Detail {
namespace {
/**
 * @brief Emits checked Part 21 records using one monotonically assigned identifier space.
 */
class ShellWriter {
public:

    /**
     * @brief Emits one AP214 product with explicit millimeter units.
     * @param bodies Immutable bodies, each containing a single connected shell.
     * @param output Destination replaced only when every entity fits.
     * @param sheets Oriented independent circular sheets.
     * @param assembly Product structure or null for an independent collection.
     * @param loose Optional independent curves and surfaces.
     * @return True after writing a complete document.
     */
    bool Write(
        std::span<const Body>          bodies,
        std::string&                   output,
        std::span<const CircularSheet> sheets,
        const Assembly*                assembly,
        const Geometry*                loose) {
        if ((bodies.empty() && sheets.empty()) || bodies.size() > kMaxRecords ||
            sheets.size() > kMaxRecords / 17 ||
            (assembly && (loose || !sheets.empty() || !assembly->IsValid(bodies.size())))) {
            return false;
        }
        text_.Add(
            "ISO-10303-21;\nHEADER;\nFILE_DESCRIPTION(('Boundary representation'),'2;1');\n"
            "FILE_NAME('part.step','',(''),(''),'Turbo Shape','Turbo Shape','');\n"
            "FILE_SCHEMA(('AUTOMOTIVE_DESIGN'));\nENDSEC;\nDATA;\n"
            "#1=APPLICATION_CONTEXT('automotive design');\n"
            "#2=APPLICATION_PROTOCOL_DEFINITION('international "
            "standard','automotive_design',2000,#1);\n"
            "#3=PRODUCT_CONTEXT('',#1,'mechanical');\n");
        if (!assembly) {
            text_.Add(
                "#4=PRODUCT('part','part','',(#3));\n"
                "#5=PRODUCT_RELATED_PRODUCT_CATEGORY('part',$,(#4));\n"
                "#6=PRODUCT_DEFINITION_FORMATION('','',#4);\n"
                "#7=PRODUCT_DEFINITION_CONTEXT('part definition',#1,'design');\n"
                "#8=PRODUCT_DEFINITION('design','',#6,#7);\n"
                "#9=PRODUCT_DEFINITION_SHAPE('','',#8);\n");
        } else {
            text_.Add("#7=PRODUCT_DEFINITION_CONTEXT('part definition',#1,'design');\n");
        }
        text_.Add(
            "#10=(LENGTH_UNIT() NAMED_UNIT(*) SI_UNIT(.MILLI.,.METRE.));\n"
            "#11=(NAMED_UNIT(*) PLANE_ANGLE_UNIT() SI_UNIT($,.RADIAN.));\n"
            "#12=(NAMED_UNIT(*) SI_UNIT($,.STERADIAN.) SOLID_ANGLE_UNIT());\n"
            "#13=UNCERTAINTY_MEASURE_WITH_UNIT(LENGTH_MEASURE(");

        /*
         * One shared STEP context must describe every part. Preserve the largest
         * stated length uncertainty so a receiving kernel can reconstruct the
         * original trim strategy. This does not change our geometric tests.
         */
        bool   curved      = false;
        double uncertainty = 0.;
        for (const auto& body : bodies) {
            if (const auto& geometry = body.Shell().geometry_) {
                curved      = true;
                uncertainty = std::max(uncertainty, geometry->uncertainty_);
                if (geometry->turn_ && !geometry->turn_->Trims().empty()) {
                    uncertainty = std::max(uncertainty, geometry->gap_);
                }
            }
        }
        if (uncertainty > 0.) {
            text_.Real(uncertainty);
        } else {
            text_.Add(curved ? "1.E-7" : "1.E-6");
        }
        text_.Add(
            "),#10,'distance_accuracy_value',"
            "'');\n"
            "#14=(GEOMETRIC_REPRESENTATION_CONTEXT(3) GLOBAL_UNCERTAINTY_ASSIGNED_CONTEXT((#13)) "
            "GLOBAL_UNIT_ASSIGNED_CONTEXT((#10,#11,#12)) REPRESENTATION_CONTEXT('',''));\n");
        std::vector<unsigned> roots;
        roots.reserve(bodies.size());
        for (const auto& body : bodies) {
            if (!body || !Shell(body)) {
                return false;
            }
            roots.push_back(next_ - 1);
        }
        if (assembly) {
            if (!Products(*assembly, roots)) {
                return false;
            }
        } else if (!roots.empty()) {
            Represent(roots, false);
        }
        roots.clear();
        roots.reserve(sheets.size());
        for (const auto& sheet : sheets) {
            if (!sheet || next_ + 32 > kMaxRecords || !Sheet(sheet)) {
                return false;
            }
            roots.push_back(next_ - 1);
        }
        if (!roots.empty()) {
            Represent(roots, true);
        }
        if (loose) {
            roots.clear();
            std::size_t next = next_;
            if (!StepEntities(text_, next, *loose, &roots) || roots.empty() ||
                next > kMaxRecords - 2) {
                return false;
            }
            next_            = static_cast<unsigned>(next);
            const auto group = Begin("GEOMETRIC_SET('',");
            List(roots);
            text_.Add(");\n");
            const auto rep = Begin("SHAPE_REPRESENTATION('',(");
            Ref(group);
            text_.Add("),#14);\n");
            Begin("SHAPE_DEFINITION_REPRESENTATION(#9,");
            Ref(rep);
            text_.Add(");\n");
        }
        text_.Add("ENDSEC;\nEND-ISO-10303-21;\n");
        return next_ - 1 <= kMaxRecords && text_.Finish(output);
    }

private:

    /**
     * @brief Emits a reference.
     * @param id Already assigned record number.
     */
    void Ref(unsigned id) {
        text_.Add("#");
        text_.Index(id);
    }

    /**
     * @brief Starts the next record.
     * @param prefix Entity name and initial fields.
     * @return Identifier of the new record.
     */
    unsigned Begin(std::string_view prefix) {
        Ref(next_);
        text_.Add("=");
        text_.Add(prefix);
        return next_++;
    }

    /**
     * @brief Writes a list of entity references.
     * @param ids Identifiers in source order.
     */
    void List(std::span<const unsigned> ids) {
        text_.Add("(");
        for (std::size_t i = 0; i < ids.size(); ++i) {
            if (i) {
                text_.Add(",");
            }
            Ref(ids[i]);
        }
        text_.Add(")");
    }

    /**
     * @brief Associates like roots with their own representation and the common product.
     * @param roots Solid or surface model IDs.
     * @param sheets Whether the roots are open surfaces.
     */
    void Represent(std::span<const unsigned> roots, bool sheets) {
        const auto representation = Begin(
            sheets ? "MANIFOLD_SURFACE_SHAPE_REPRESENTATION('sheets',"
                   : "ADVANCED_BREP_SHAPE_REPRESENTATION('part',");
        List(roots);
        text_.Add(",#14);\n");
        Begin("SHAPE_DEFINITION_REPRESENTATION(#9,");
        Ref(representation);
        text_.Add(");\n");
    }

    /**
     * @brief Emits a Cartesian point or direction using round-trippable doubles.
     * @param p Finite vector in world coordinates.
     * @param direction True for a direction.
     * @return Entity identifier.
     */
    unsigned Coordinates(const glm::dvec3& p, bool direction = false) {
        const auto id = Begin(direction ? "DIRECTION('',(" : "CARTESIAN_POINT('',(");
        for (int i = 0; i < 3; ++i) {
            if (i) {
                text_.Add(",");
            }
            text_.Real(p[i]);
        }
        text_.Add("));\n");
        return id;
    }

    /**
     * @brief Creates a unit placement shared by a plane and its concentric circles.
     * @param plane Outward affine surface.
     * @param reverse Whether the face uses the back of this plane.
     * @return Placement entity identifier.
     */
    unsigned Placement(const PlaneForm& plane, bool reverse) {
        const auto normal = glm::normalize(glm::cross(plane.du_, plane.dv_));
        const auto origin = Coordinates(plane.origin_);
        const auto axis   = Coordinates(reverse ? -normal : normal, true);
        const auto x      = Coordinates(glm::normalize(plane.du_), true);
        const auto frame  = Begin("AXIS2_PLACEMENT_3D('',");
        Ref(origin);
        text_.Add(",");
        Ref(axis);
        text_.Add(",");
        Ref(x);
        text_.Add(");\n");
        return frame;
    }

    /**
     * @brief Emits a quoted Part 21 name with literal apostrophes escaped.
     * @param value Owned product or occurrence name.
     * @return False for control bytes that cannot be encoded in a single record.
     */
    bool Label(std::string_view value) {
        text_.Add("'");
        while (!value.empty()) {
            const auto end  = value.find('\'');
            const auto span = value.substr(0, end);
            if (std::ranges::any_of(span, [](unsigned char c) { return c < 32 || c == 127; })) {
                return false;
            }
            text_.Add(span);
            if (end == value.npos) {
                break;
            }
            text_.Add("''");
            value.remove_prefix(end + 1);
        }
        text_.Add("'");
        return text_.Valid();
    }

    /**
     * @brief Emits a relative frame or a general affine transformation operator.
     * @param transform Validated child-to-parent matrix.
     * @param placement Receives true for an orthonormal right-handed frame.
     * @return Entity ID of the target. Operators retain their independent column scales.
     */
    unsigned Target(const glm::dmat4& transform, bool& placement) {
        const glm::dvec3 x(transform[0]), y(transform[1]), z(transform[2]), origin(transform[3]);
        const auto       sx = glm::length(x), sy = glm::length(y), sz = glm::length(z);
        placement = std::abs(sx - 1.) < 1e-14 && std::abs(sy - 1.) < 1e-14 &&
                    std::abs(glm::dot(x, y)) < 1e-14 && glm::length(glm::cross(x, y) - z) < 1e-14;
        if (placement) {
            return Placement({origin, x, y}, false);
        }
        const auto a = Coordinates(x / sx, true), b = Coordinates(y / sy, true),
                   c     = Coordinates(z / sz, true);
        const auto point = Coordinates(origin);
        const auto op    = Begin("CARTESIAN_TRANSFORMATION_OPERATOR_3D_NON_UNIFORM('','',");
        Ref(a);
        text_.Add(",");
        Ref(b);
        text_.Add(",");
        Ref(point);
        text_.Add(",");
        text_.Real(sx);
        text_.Add(",");
        Ref(c);
        text_.Add(",");
        text_.Real(sy);
        text_.Add(",");
        text_.Real(sz);
        text_.Add(");\n");
        return op;
    }

    /**
     * @brief Serializes product definitions once and their placements separately.
     * @param assembly Checked graph of reusable parts.
     * @param roots STEP body identifiers in local definition order.
     * @return False if any name or reference cannot be represented.
     */
    bool Products(const Assembly& assembly, std::span<const unsigned> roots) {
        const auto            origin = Placement({}, false);
        std::vector<unsigned> definitions, representations, operators, items;
        for (const auto& part : assembly.parts_) {
            if (next_ >= kMaxRecords || !text_.Valid()) {
                return false;
            }
            const auto product = Begin("PRODUCT('part-");
            text_.Index(definitions.size() + 1);
            text_.Add("',");
            if (!Label(part.name_)) {
                return false;
            }
            text_.Add(",'',(#3));\n");
            const auto formation = Begin("PRODUCT_DEFINITION_FORMATION('','',");
            Ref(product);
            text_.Add(");\n");
            definitions.push_back(Begin("PRODUCT_DEFINITION('design','',"));
            Ref(formation);
            text_.Add(",#7);\n");
            const auto shape = Begin("PRODUCT_DEFINITION_SHAPE('','',");
            Ref(definitions.back());
            text_.Add(");\n");

            /*
             * The placement belongs to the parent representation. Preserve the
             * child's own origin even when the same definition is used repeatedly.
             */
            items.assign(1, origin);
            for (const auto& use : part.children_) {
                bool       frame;
                const auto target = Target(use.transform_, frame);
                if (frame) {
                    items.push_back(target);
                    operators.push_back(Begin("ITEM_DEFINED_TRANSFORMATION('','',"));
                    Ref(origin);
                    text_.Add(",");
                    Ref(target);
                    text_.Add(");\n");
                } else {
                    operators.push_back(target);
                }
            }
            const auto rep = Begin("SHAPE_REPRESENTATION('',");
            representations.push_back(rep);
            List(items);
            text_.Add(",#14);\n");
            Begin("SHAPE_DEFINITION_REPRESENTATION(");
            Ref(shape);
            text_.Add(",");
            Ref(rep);
            text_.Add(");\n");
            if (!part.bodies_.empty()) {
                items.clear();
                for (const auto body : part.bodies_) {
                    items.push_back(roots[body]);
                }
                const auto brep = Begin("ADVANCED_BREP_SHAPE_REPRESENTATION('',");
                List(items);
                text_.Add(",#14);\n");
                Begin("SHAPE_REPRESENTATION_RELATIONSHIP('','',");
                Ref(rep);
                text_.Add(",");
                Ref(brep);
                text_.Add(");\n");
            }
        }

        /*
         * All definitions now have stable references, including forward links
         * to children emitted later in the source order.
         */
        std::size_t op = 0;
        for (std::size_t i = 0; i < definitions.size(); ++i) {
            for (const auto& use : assembly.parts_[i].children_) {
                if (next_ + 4 > kMaxRecords) {
                    return false;
                }
                const auto occurrence = Begin("NEXT_ASSEMBLY_USAGE_OCCURRENCE(");
                if (!Label(use.name_)) {
                    return false;
                }
                text_.Add(",'','',");
                Ref(definitions[i]);
                text_.Add(",");
                Ref(definitions[use.part_]);
                text_.Add(",$);\n");
                const auto shape = Begin("PRODUCT_DEFINITION_SHAPE('','',");
                Ref(occurrence);
                text_.Add(");\n");
                const auto link = Begin("(REPRESENTATION_RELATIONSHIP('','',");
                Ref(representations[use.part_]);
                text_.Add(",");
                Ref(representations[i]);
                text_.Add(") REPRESENTATION_RELATIONSHIP_WITH_TRANSFORMATION(");
                Ref(operators[op++]);
                text_.Add(") SHAPE_REPRESENTATION_RELATIONSHIP());\n");
                Begin("CONTEXT_DEPENDENT_SHAPE_REPRESENTATION(");
                Ref(link);
                text_.Add(",");
                Ref(shape);
                text_.Add(");\n");
            }
        }
        return text_.Valid();
    }

    /**
     * @brief Associates one plane with an existing placement.
     * @param frame Axis placement identifier.
     * @return Plane entity identifier.
     */
    unsigned Support(unsigned frame) {
        const auto id = Begin("PLANE('',");
        Ref(frame);
        text_.Add(");\n");
        return id;
    }

    /**
     * @brief Preserves the analytic cylinder or frustum of a native rational wall.
     * @param form Original placement and radius in millimeters.
     * @return Analytic wall entity or zero for an unrepresentable semi-angle.
     */
    unsigned Wall(const AxialForm& form) {
        const auto frame = Placement({form.origin_, form.x_, glm::cross(form.z_, form.x_)}, false);
        const bool cone  = form.radius_ != form.end_radius_;
        const auto angle = cone ? std::atan2(form.end_radius_ - form.radius_, form.height_) : 0.;
        if (cone && !ValidConeAngle(angle)) {
            return 0;
        }
        const auto id = Begin(cone ? "CONICAL_SURFACE(''," : "CYLINDRICAL_SURFACE('',");
        Ref(frame);
        text_.Add(",");
        text_.Real(form.radius_);
        if (cone) {
            text_.Add(",");
            text_.Real(angle);
        }
        text_.Add(");\n");
        return id;
    }

    /**
     * @brief Writes a full turn with a single shared start and end vertex.
     * @param sheet Exact disk or annulus.
     * @param frame Placement shared with the support plane.
     * @param inner Whether to orient the use clockwise around a hole.
     * @return Face bound identifier.
     */
    unsigned Circle(const CircularSheet& sheet, unsigned frame, bool inner) {
        const auto& plane  = sheet.plane_;
        const auto  radius = inner ? sheet.inner_radius_ : sheet.radius_;
        const auto  angle  = sheet.inner_angle_;
        const auto  radial =
            inner ? std::cos(angle) * plane.du_ + std::sin(angle) * plane.dv_ : plane.du_;
        const auto start  = Coordinates(plane.origin_ + radius * radial);
        const auto vertex = Begin("VERTEX_POINT('',");
        Ref(start);
        text_.Add(");\n");
        const auto circle = Begin("CIRCLE('',");
        Ref(frame);
        text_.Add(",");
        text_.Real(radius);
        text_.Add(");\n");
        const auto edge = Begin("EDGE_CURVE('',");
        Ref(vertex);
        text_.Add(",");
        Ref(vertex);
        text_.Add(",");
        Ref(circle);
        text_.Add(",.T.);\n");
        const auto use = Begin("ORIENTED_EDGE('',*,*,");
        Ref(edge);
        text_.Add(inner ? ",.F.);\n" : ",.T.);\n");
        const auto loop = Begin("EDGE_LOOP('',(");
        Ref(use);
        text_.Add("));\n");
        const auto bound = Begin(inner ? "FACE_BOUND(''," : "FACE_OUTER_BOUND('',");
        Ref(loop);
        text_.Add(",.T.);\n");
        return bound;
    }

    /**
     * @brief Encodes an open sheet separately from closed solid roots.
     * @param sheet Checked disk or annulus.
     * @return True if all records fit the output buffer.
     */
    bool Sheet(const CircularSheet& sheet) {
        const auto frame = Placement(sheet.plane_, false);
        const auto plane = Support(frame);
        bounds_.clear();
        bounds_.push_back(Circle(sheet, frame, false));
        if (sheet.inner_radius_ > 0.) {
            bounds_.push_back(Circle(sheet, frame, true));
        }
        const auto face = Begin("ADVANCED_FACE('',");
        List(bounds_);
        text_.Add(",");
        Ref(plane);
        text_.Add(",.T.);\n");
        const auto shell = Begin("OPEN_SHELL('',(");
        Ref(face);
        text_.Add("));\n");
        Begin("SHELL_BASED_SURFACE_MODEL('',(");
        Ref(shell);
        text_.Add("));\n");
        return text_.Valid();
    }

    /**
     * @brief Emits a native spline and returns its final entity record.
     * @param u Curve or tensor U space.
     * @param v Tensor V space or null for a spatial curve.
     * @param points Homogeneous controls in native order.
     * @return Spline record identifier, or zero on failure.
     */
    unsigned Spline(const Basis& u, const Basis* v, std::span<const glm::dvec4> points) {
        std::size_t next = next_;
        if (!StepSpline(text_, next, u, v, points)) {
            return 0;
        }
        next_ = unsigned(next);
        return next_ - 1;
    }

    /**
     * @brief Emits a native spatial spline, restoring a full closed rim when lossless.
     * @param shell Checked source boundary.
     * @param pair Opposite uses.
     * @param curve Exact bounded edge curve.
     * @return STEP entity number, or zero on failure.
     */
    unsigned SpatialCurve(const Boundary& shell, glm::uvec2 pair, const Curve& curve) {
        const auto  range = curve.Space().Range();
        const auto& g     = *shell.geometry_;

        /*
         * A clamped interval crossing the circle's seam can be recognized as
         * a different analytic arc on the next import. Restore its periodic
         * carrier only when the same interval reproduces every knot and control.
         */
        if (range.x >= 0. && range.x < 4. && range.y <= range.x + 4. &&
            curve.Space().Degree() == 2) {
            for (const auto id : {pair.x, pair.y}) {
                const auto  face    = shell.loops_[shell.uses_[id].loop_].face_;
                const auto* support = g.surfaces_[face].LinearSupport();
                if (!support || g.sides_[id] >= 2) {
                    continue;
                }
                const auto      origin = support->origin_ + g.transverse_[id].x * support->z_;
                const PlaneForm frame{origin, support->x_, glm::cross(support->z_, support->x_)};
                const auto radius = g.sides_[id] == 0 ? support->radius_ : support->end_radius_;
                const auto arc    = RimCurve(frame, radius, range);
                if (arc && arc->Space() == curve.Space() &&
                    std::ranges::equal(arc->Controls(), curve.Controls())) {
                    if (const auto turn = RimCurve(frame, radius, {0., 4.})) {
                        return Spline(turn->Space(), nullptr, turn->Controls());
                    }
                }
            }
        }
        /*
         * Preserve the analytic meridian of a spherical or toroidal belt.
         * A general spline carrier loses its exact circle pcurve on import.
         */
        if (curve.Space().Degree() == 2 && curve.Space().Count() == 3 &&
            curve.Space().Range() == glm::dvec2(0., 1.)) {
            const auto meridian = [&](unsigned use) {
                const auto& face  = g.surfaces_[shell.loops_[shell.uses_[use].loop_].face_];
                const auto  patch = RecognizeRevolution(face);
                return patch && patch->analytic_ && patch->analytic_->kind_ != AxialKind::LINEAR &&
                       patch->turn_.swap_ == (g.sides_[use] >= 2);
            };
            PlaneForm  frame;
            const auto radius = CircularFrame(curve, frame);
            if (radius > 0. && meridian(pair.x) && meridian(pair.y)) {
                /*
                 * Put the periodic seam outside the bounded edge. An endpoint
                 * on the seam admits two different inverse parameter values.
                 */
                const auto normal    = glm::cross(frame.du_, frame.dv_);
                const auto mid       = curve.Controls()[1];
                frame.du_            = glm::normalize(frame.origin_ - glm::dvec3(mid) / mid.w);
                frame.dv_            = glm::cross(normal, frame.du_);
                const auto placement = Placement(frame, false);
                const auto circle    = Begin("CIRCLE('',");
                Ref(placement);
                text_.Add(",");
                text_.Real(radius);
                text_.Add(");\n");
                return circle;
            }
        }
        return Spline(curve.Space(), nullptr, curve.Controls());
    }

    /**
     * @brief Writes a three-dimensional spline with both increasing parameter curves.
     * @param shell Checked source shell.
     * @param pair Positive and negative use of one spatial edge.
     * @param curve Shared spatial edge.
     * @param supports STEP surface identifiers in face order.
     * @return SURFACE_CURVE or SEAM_CURVE identifier, zero on failure.
     */
    unsigned Contact(
        const Boundary&           shell,
        glm::uvec2                pair,
        const Curve&              curve,
        std::span<const unsigned> supports) {
        const auto spatial = Spline(curve.Space(), nullptr, curve.Controls());
        if (!spatial) {
            return 0;
        }
        std::array<unsigned, 2> trims{};
        for (int k = 0; k < 2; ++k) {
            const auto  use  = pair[k];
            const auto  face = shell.loops_[shell.uses_[use].loop_].face_;
            const auto  uv   = StepContact(shell, use);
            std::size_t next = next_;
            if (!uv || !StepSpline(text_, next, uv->Space(), nullptr, uv->Controls(), true)) {
                return 0;
            }
            next_                     = unsigned(next);
            const auto representation = Begin("DEFINITIONAL_REPRESENTATION('',(");
            Ref(representation - 1);
            text_.Add("),");
            Ref(parameter_context_);
            text_.Add(");\n");
            trims[k] = Begin("PCURVE('',");
            Ref(supports[face]);
            text_.Add(",");
            Ref(representation);
            text_.Add(");\n");
        }
        const bool seam = shell.uses_[pair.x].loop_ == shell.uses_[pair.y].loop_;
        const auto id   = Begin(seam ? "SEAM_CURVE(''," : "SURFACE_CURVE('',");
        Ref(spatial);
        text_.Add(",");
        List(trims);
        text_.Add(",.CURVE_3D.);\n");
        return id;
    }

    /**
     * @brief Emits a support before its referring trims or face.
     * @param shell Source boundary.
     * @param index Face identifier.
     * @param reverse Selects the reversed placement for a plane.
     * @return Support identifier or zero when its net cannot be encoded.
     */
    unsigned FaceSupport(const Boundary& shell, unsigned index, bool reverse) {
        if (const auto& g = shell.geometry_) {
            const auto& surface = g->surfaces_[index];
            if (const auto* wall = surface.LinearSupport()) {
                return Wall(*wall);
            }
            if (const auto* net = surface.ControlNet()) {
                return Spline(net->basis_[0], &net->basis_[1], net->controls_);
            }
        }
        return Support(Placement(shell.faces_[index].plane_, reverse));
    }

    /**
     * @brief Emits one spatial curve and one topological edge shared by two oriented edge uses.
     * @param shell Source shell.
     * @param pair Directed use indices, the first defining the positive direction.
     * @param base First point record, followed by its vertex and the remaining pairs.
     * @param supports Prewritten surfaces for explicit parameter curves, empty otherwise.
     * @return Edge curve identifier.
     */
    unsigned Edge(
        const Boundary&           shell,
        glm::uvec2                pair,
        unsigned                  base,
        std::span<const unsigned> supports) {
        const auto  a = shell.uses_[pair.x].vertex_, b = shell.uses_[pair.y].vertex_;
        unsigned    line;
        const auto  index = shell.uses_[pair.x].edge_;
        const auto* curve = shell.geometry_ && shell.geometry_->curves_[index]
                                ? &*shell.geometry_->curves_[index]
                                : nullptr;
        const bool  generator =
            curve && curve->Space().Degree() == 1 && curve->Space().Count() == 2 &&
            curve->Controls()[0].w == 1. && curve->Controls()[1].w == 1. &&
            (shell.geometry_->surfaces_[shell.loops_[shell.uses_[pair.x].loop_].face_]
                 .LinearSupport() ||
             shell.geometry_->surfaces_[shell.loops_[shell.uses_[pair.y].loop_].face_]
                 .LinearSupport());
        if (curve && !generator) {
            line = supports.empty() ? SpatialCurve(shell, pair, *curve)
                                    : Contact(shell, pair, *curve, supports);
            if (!line) {
                return 0;
            }
        } else {
            const auto range = generator ? curve->Space().Range() : glm::dvec2{0., 1.};
            const auto d     = (shell.vertices_[b] - shell.vertices_[a]) / (range.y - range.x);
            const auto start =
                range.x == 0. ? base + 2 * a : Coordinates(shell.vertices_[a] - d * range.x);
            const auto direction = Coordinates(glm::normalize(d), true);
            const auto vector    = Begin("VECTOR('',");
            Ref(direction);
            text_.Add(",");
            text_.Real(glm::length(d));
            text_.Add(");\n");
            line = Begin("LINE('',");
            Ref(start);
            text_.Add(",");
            Ref(vector);
            text_.Add(");\n");
        }
        const auto edge = Begin("EDGE_CURVE('',");
        Ref(base + 2 * a + 1);
        text_.Add(",");
        Ref(base + 2 * b + 1);
        text_.Add(",");
        Ref(line);
        text_.Add(",.T.);\n");
        return edge;
    }

    /**
     * @brief Writes every original trim edge exactly once for this loop.
     * @param shell Boundary containing the loop.
     * @param loop Oriented edge range.
     * @param outer Whether this is the exterior ring.
     * @return Face bound identifier.
     */
    unsigned Bound(const Boundary& shell, const Loop& loop, bool outer) {
        const auto first = next_;
        for (auto i = loop.first_; i < loop.first_ + loop.size_; ++i) {
            const auto edge = shell.uses_[i].edge_;
            Begin("ORIENTED_EDGE('',*,*,");
            Ref(edges_[edge]);
            text_.Add(shell.edges_[edge].x == i ? ",.T.);\n" : ",.F.);\n");
        }
        const auto ring = Begin("EDGE_LOOP('',(");
        for (unsigned i = 0; i < loop.size_; ++i) {
            if (i) {
                text_.Add(",");
            }
            Ref(first + i);
        }
        text_.Add("));\n");
        const auto id = Begin(outer ? "FACE_OUTER_BOUND(''," : "FACE_BOUND('',");
        Ref(ring);
        text_.Add(",.T.);\n");
        return id;
    }

    /**
     * @brief Serializes one solid without emitting triangulation diagonals or coincident copies.
     * @param body Verified closed body.
     * @return True if the per-document record and byte limits still hold.
     */
    bool Shell(const Body& body) {
        const auto& g = body.Shell().geometry_;
        if (g && g->turn_ && g->turn_->Trims().empty()) {
            return g->turn_->Charts() && Shell(g->turn_->Charts());
        }
        const auto& shell    = body.Shell();
        const auto  required = 2 * shell.vertices_.size() + 4 * shell.edges_.size() +
                               shell.uses_.size() + 2 * shell.loops_.size() +
                               6 * shell.faces_.size() + 2;
        if (next_ + required + 1 > kMaxRecords) {
            return false;
        }
        const auto base = next_;
        for (const auto& p : shell.vertices_) {
            const auto point = Coordinates(p);
            Begin("VERTEX_POINT('',");
            Ref(point);
            text_.Add(");\n");
        }
        std::vector<unsigned> supports;
        if (g && g->turn_) {
            if (!parameter_context_) {
                parameter_context_ = Begin(
                    "(GEOMETRIC_REPRESENTATION_CONTEXT(2) "
                    "PARAMETRIC_REPRESENTATION_CONTEXT() REPRESENTATION_CONTEXT('2D "
                    "SPACE',''));\n");
            }
            supports.reserve(shell.faces_.size());
            for (unsigned i = 0; i < shell.faces_.size(); ++i) {
                const auto support = FaceSupport(shell, i, g->reversed_[i]);
                if (!support) {
                    return false;
                }
                supports.push_back(support);
            }
        }
        edges_.clear();
        edges_.reserve(shell.edges_.size());
        for (const auto e : shell.edges_) {
            edges_.push_back(Edge(shell, e, base, supports));
            if (!edges_.back()) {
                return false;
            }
        }
        faces_.clear();
        faces_.reserve(shell.faces_.size());
        const auto sketch = body.SketchFace();
        for (unsigned i = 0; i < shell.faces_.size(); ++i) {
            const auto& face    = shell.faces_[i];
            const bool  reverse = g ? g->reversed_[i] : sketch == i && body.Height() > 0.;
            const auto  support = supports.empty() ? FaceSupport(shell, i, reverse) : supports[i];
            if (!support) {
                return false;
            }
            bounds_.clear();
            for (unsigned j = 0; j < face.size_; ++j) {
                bounds_.push_back(Bound(shell, shell.loops_[face.first_ + j], j == 0));
            }
            faces_.push_back(Begin("ADVANCED_FACE('',"));
            List(bounds_);
            text_.Add(",");
            Ref(support);
            text_.Add(reverse ? ",.F.);\n" : ",.T.);\n");
        }

        /*
         * STEP stores a set of faces. Prefer the sketch face first so an unmodified
         * exchange can recover its native plane and the signed editing direction.
         */
        if (sketch && *sketch) {
            std::rotate(faces_.begin(), faces_.begin() + *sketch, faces_.begin() + *sketch + 1);
        }
        const auto outer = Begin("CLOSED_SHELL('',");
        List(faces_);
        text_.Add(");\n");
        Begin("MANIFOLD_SOLID_BREP('',");
        Ref(outer);
        text_.Add(");\n");
        return text_.Valid();
    }

    /**
     * @brief Transactional text storage, next identifier and reusable references per solid.
     */
    Text                  text_;
    unsigned              parameter_context_ = 0;
    unsigned              next_              = 15;
    std::vector<unsigned> edges_, faces_, bounds_;
};
}

/**
 * @brief Encodes connected planar shells in one product.
 * @param bodies Immutable solids in millimeters.
 * @param output Destination replaced only on complete success.
 * @param sheets Additional surface model roots.
 * @param assembly Optional nested product definitions.
 * @param loose Additional independent geometry for a non-assembly document.
 * @return True when all body and sheet records were written.
 */
bool WriteStepBodies(
    std::span<const Body>          bodies,
    std::string&                   output,
    std::span<const CircularSheet> sheets,
    const Assembly*                assembly,
    const Geometry*                loose) {
    return ShellWriter{}.Write(bodies, output, sheets, assembly, loose);
}
}

}
