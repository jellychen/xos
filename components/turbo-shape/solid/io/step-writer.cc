/**
 * @file step-writer.cc
 * @brief Encodes exact spline and analytic geometry as STEP Part 21 records.
 * @details C++20 adaptation of SolidCore geometry. See solid/NOTICE.
 */

#include "text.h"

#include <algorithm>

namespace XOS::TS::Solid {

namespace Detail {
namespace {
/**
 * @brief Writes distinct knots or their run lengths in STEP order.
 * @param out Candidate text.
 * @param basis Native parameter space.
 * @param counts True to emit multiplicities.
 * @param comma Whether this list follows a preceding field.
 */
void Knots(Text& out, const Basis& basis, bool counts, bool comma = true) {
    const auto k = basis.Knots();
    out.Add(comma ? ",(" : "(");
    for (std::size_t first = 0; first < k.size();) {
        auto last = first + 1;
        while (last < k.size() && k[last] == k[first]) {
            ++last;
        }
        if (first) {
            out.Add(",");
        }
        if (counts) {
            out.Index(last - first);
        } else {
            out.Real(k[first]);
        }
        first = last;
    }
    out.Add(")");
}

/**
 * @brief Transposes U-fastest controls into STEP columns directly in the output.
 * @param out Candidate text.
 * @param width U control count.
 * @param height V control count, one for a curve.
 * @param emit Writes an item given its row-major index.
 */
void Array(Text& out, std::size_t width, std::size_t height, const auto& emit) {
    out.Add("(");
    for (std::size_t i = 0; i < width; ++i) {
        if (i) {
            out.Add(",");
        }
        if (height > 1) {
            out.Add("(");
        }
        for (std::size_t j = 0; j < height; ++j) {
            if (j) {
                out.Add(",");
            }
            emit(j * width + i);
        }
        if (height > 1) {
            out.Add(")");
        }
    }
    out.Add(")");
}

}

/**
 * @brief Writes one rational or polynomial STEP spline and its Cartesian controls.
 * @param out In-progress file.
 * @param next Next free positive record identifier.
 * @param u First direction.
 * @param v Optional second direction, absent for a curve.
 * @param controls Homogeneous coordinates in row-major order.
 * @param parameter Selects two-dimensional control points for a PCURVE.
 * @return Whether the shape is expressible with the supported records.
 */
bool StepSpline(
    Text&                       out,
    std::size_t&                next,
    const Basis&                u,
    const Basis*                v,
    std::span<const glm::dvec4> controls,
    bool                        parameter) {
    if ((parameter && v) || controls.empty() || next > Detail::kMaxRecords ||
        controls.size() > Detail::kMaxRecords - next) {
        return false;
    }
    const auto start    = next;
    bool       rational = false;
    for (const auto& h : controls) {
        if (!(h.w > 0.) || !out.Valid()) {
            return false;
        }
        rational |= h.w != 1.;
        out.Add("#");
        out.Index(next++);
        out.Add("=CARTESIAN_POINT('',(");
        for (int i = 0; i < (parameter ? 2 : 3); ++i) {
            if (i) {
                out.Add(",");
            }
            out.Real(h[i] / h.w);
        }
        out.Add("));\n");
    }
    const auto width = u.Count(), height = v ? v->Count() : 1;
    out.Add("#");
    out.Index(next++);
    out.Add("=");
    if (rational) {
        out.Add(v ? "(BOUNDED_SURFACE() B_SPLINE_SURFACE(" : "(BOUNDED_CURVE() B_SPLINE_CURVE(");
    } else {
        out.Add(v ? "B_SPLINE_SURFACE_WITH_KNOTS(''," : "B_SPLINE_CURVE_WITH_KNOTS('',");
    }
    out.Index(u.Degree());
    if (v) {
        out.Add(",");
        out.Index(v->Degree());
    }
    out.Add(",");
    Array(out, width, height, [&](std::size_t i) {
        out.Add("#");
        out.Index(start + i);
    });
    out.Add(v ? ",.UNSPECIFIED.,.U.,.U.,.U." : ",.UNSPECIFIED.,.U.,.U.");
    if (rational) {
        out.Add(v ? ") B_SPLINE_SURFACE_WITH_KNOTS(" : ") B_SPLINE_CURVE_WITH_KNOTS(");
    }
    for (bool counts : {true, false}) {
        Knots(out, u, counts, !rational || !counts);
        if (v) {
            Knots(out, *v, counts);
        }
    }
    out.Add(",.UNSPECIFIED.)");
    if (rational) {
        out.Add(
            v ? " GEOMETRIC_REPRESENTATION_ITEM() RATIONAL_B_SPLINE_SURFACE("
              : " CURVE() GEOMETRIC_REPRESENTATION_ITEM() RATIONAL_B_SPLINE_CURVE(");
        Array(out, width, height, [&](std::size_t i) { out.Real(controls[i].w); });
        out.Add(v ? ") REPRESENTATION_ITEM('') SURFACE())" : ") REPRESENTATION_ITEM(''))");
    }
    out.Add(";\n");
    return out.Valid();
}

namespace {
/**
 * @brief Writes an analytic sphere or torus without approximating its parameterization.
 * @param out Text under construction.
 * @param next Next available identifier.
 * @param form Analytic surface in its placed frame.
 * @return False if a finite extent or a trim would be lost.
 */
bool StepAxial(Text& out, std::size_t& next, const AxialForm& form) {
    if (form.kind_ == AxialKind::LINEAR || next > Detail::kMaxRecords - 4) {
        return false;
    }
    const auto start = next;
    for (const auto* v : {&form.origin_, &form.z_, &form.x_}) {
        out.Add("#");
        out.Index(next++);
        out.Add(v == &form.origin_ ? "=CARTESIAN_POINT('',(" : "=DIRECTION('',(");
        out.Real(v->x);
        out.Add(",");
        out.Real(v->y);
        out.Add(",");
        out.Real(v->z);
        out.Add("));\n");
    }
    out.Add("#");
    out.Index(next++);
    out.Add("=AXIS2_PLACEMENT_3D('',#");
    out.Index(start);
    out.Add(",#");
    out.Index(start + 1);
    out.Add(",#");
    out.Index(start + 2);
    out.Add(");\n#");
    out.Index(next++);
    const bool torus = form.kind_ == AxialKind::TORUS;
    out.Add(torus ? "=TOROIDAL_SURFACE('',#" : "=SPHERICAL_SURFACE('',#");
    out.Index(start + 3);
    out.Add(",");
    out.Real(form.radius_);
    if (torus) {
        out.Add(",");
        out.Real(form.end_radius_);
    }
    out.Add(");\n");
    return out.Valid();
}
}

bool StepEntities(
    Text&                  out,
    std::size_t&           next,
    const Geometry&        data,
    std::vector<unsigned>* members) {
    for (const auto& curve : data.curves_) {
        if (!StepSpline(out, next, curve.Space(), nullptr, curve.Controls())) {
            return false;
        }
        if (members) {
            members->push_back(static_cast<unsigned>(next - 1));
        }
    }
    for (const auto& surface : data.surfaces_) {
        if (const auto* axial = std::get_if<AxialForm>(surface.Form())) {
            if (!StepAxial(out, next, *axial)) {
                return false;
            }
            if (members) {
                members->push_back(static_cast<unsigned>(next - 1));
            }
            continue;
        }
        const auto* net = std::get_if<Tensor>(surface.Form());
        if (!net || !StepSpline(out, next, net->basis_[0], &net->basis_[1], net->controls_)) {
            return false;
        }
        if (members) {
            members->push_back(static_cast<unsigned>(next - 1));
        }
    }
    return out.Valid();
}

/**
 * @brief Writes geometric entities without claiming a solid or an assembly.
 * @param data Exact curves and tensor patches.
 * @param output Buffer replaced only after successful encoding.
 * @return True when all entities are supported.
 */
bool WriteStep(const Geometry& data, std::string& output) {
    Text out;
    out.Add(
        "ISO-10303-21;\nHEADER;\nFILE_DESCRIPTION(('Standalone geometry'),'2;1');\n"
        "FILE_NAME('','',(''),(''),'Turbo Shape','Turbo Shape','');\n"
        "FILE_SCHEMA(('AUTOMOTIVE_DESIGN'));\nENDSEC;\nDATA;\n");
    std::size_t next = 1;
    if (!StepEntities(out, next, data, nullptr)) {
        return false;
    }
    out.Add("ENDSEC;\nEND-ISO-10303-21;\n");
    return out.Finish(output);
}
}

}
