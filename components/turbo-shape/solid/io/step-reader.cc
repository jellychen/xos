/**
 * @file step-reader.cc
 * @brief Resolves STEP B-spline geometry, preserving native knots, weights and tensor order.
 * @details C++20 adaptation of SolidCore geometry. See solid/NOTICE.
 */

#include "step-space.h"

#include "solid/runtime/work-scope.h"

#include <unordered_map>
#include <unordered_set>

namespace XOS::TS::Solid {

namespace Detail {
namespace {
using Points     = std::unordered_map<unsigned, glm::dvec3>;
using View       = std::string_view;
using Placements = std::unordered_map<unsigned, std::array<unsigned, 3>>;
using Analytic   = std::pair<AxialKind, View>;

/**
 * @brief Simple and complex STEP records share a single set of borrowed attributes.
 */
struct Spline {
    /**
     * @brief Component arguments or a flattened simple-entity argument list.
     */
    View main_, knots_, weights_;

    /**
     * @brief Surface or curve and simple or complex encoding.
     */
    bool surface_ = false, complex_ = false;
};

/**
 * @brief Resolves a sphere or ring torus from its local placement.
 * @param entity Exact profile and argument list.
 * @param points Referenced Cartesian origins.
 * @param directions Referenced axis vectors.
 * @param placements Triples of origin, axis and radial direction identifiers.
 * @return Bounded surface or an empty handle on an invalid frame or reference.
 */
Surface Axial(
    const Analytic&   entity,
    const Points&     points,
    const Points&     directions,
    const Placements& placements) {
    StepCursor reader(entity.second);
    unsigned   id;
    AxialForm  form;
    form.kind_ = entity.first;
    if (!reader.Next().starts_with('\'') || !reader.Take(",") || !reader.Reference(id) ||
        !reader.Take(",") || !Number(reader.Next(), form.radius_)) {
        return {};
    }
    if (form.kind_ == AxialKind::TORUS &&
        (!reader.Take(",") || !Number(reader.Next(), form.end_radius_))) {
        return {};
    }
    const auto frame = placements.find(id);
    if (!reader.Done() || frame == placements.end()) {
        return {};
    }
    const auto& [center, z, x] = frame->second;
    if (!points.contains(center) || !directions.contains(z) || !directions.contains(x)) {
        return {};
    }
    form.origin_ = points.at(center);
    form.z_      = directions.at(z);
    form.x_      = directions.at(x);
    return Surface::Axial(form);
}

/**
 * @brief Reads a comma-separated list and checks both syntax and capacity.
 * @param content Parenthesis-free list interior.
 * @param consume Reads one item and returns its validity.
 * @return True if at least one item was consumed and no trailing text remained.
 */
bool Items(View content, const auto& consume) {
    StepCursor input(content);
    do {
        if (!consume(input)) {
            return false;
        }
    } while (input.Take(","));
    return input.Done();
}

/**
 * @brief Reads a Cartesian control in its original model units.
 * @param fields Point entity arguments.
 * @param point World vector with implicit zero Z for planar curves.
 * @return True for exactly two or three finite components.
 */
bool Cartesian(View fields, glm::dvec3& point) {
    StepCursor input(fields);
    View       coords;
    if (!input.Next().starts_with('\'') || !input.Take(",") || !input.Group(coords) ||
        !input.Done()) {
        return false;
    }
    int count = 0;
    return Items(
               coords,
               [&](StepCursor& row) { return count < 3 && Number(row.Next(), point[count++]); }) &&
           count >= 2;
}

/**
 * @brief Parses one rational complex entity by explicit component names.
 * @param fields Group of named components.
 * @param shape Borrowed attributes to populate.
 * @return True only for a consistent pair of matching spline and knot components.
 */
bool Complex(View fields, Spline& shape) {
    StepCursor input(fields);
    shape.complex_ = true;
    bool curve = false, surface = false;
    while (!input.Done()) {
        const auto key = input.Next();
        View       value;
        if (key.empty() || !input.Group(value)) {
            return false;
        }
        if (key == "B_SPLINE_SURFACE" || key == "B_SPLINE_CURVE") {
            if (!shape.main_.empty() || value.empty()) {
                return false;
            }
            shape.main_ = value;
        } else if (key == "B_SPLINE_SURFACE_WITH_KNOTS" || key == "B_SPLINE_CURVE_WITH_KNOTS") {
            if (!shape.knots_.empty() || value.empty()) {
                return false;
            }
            shape.knots_ = value;
        } else if (key == "RATIONAL_B_SPLINE_SURFACE" || key == "RATIONAL_B_SPLINE_CURVE") {
            StepCursor weights(value);
            if (!shape.weights_.empty() || !weights.Group(shape.weights_) ||
                shape.weights_.empty() || !weights.Done()) {
                return false;
            }
        } else if (key == "REPRESENTATION_ITEM") {
            StepCursor item(value);
            if (!item.Next().starts_with('\'') || !item.Done()) {
                return false;
            }
        } else if (
            !(key == "BOUNDED_CURVE" || key == "CURVE" || key == "SURFACE" ||
              key == "BOUNDED_SURFACE" || key == "GEOMETRIC_REPRESENTATION_ITEM") ||
            !Trim(value).empty()) {
            return false;
        }
        curve |= key.find("CURVE") != key.npos;
        surface |= key.find("SURFACE") != key.npos;
    }
    shape.surface_ = surface;
    return curve != surface && !shape.main_.empty() && !shape.knots_.empty();
}

/**
 * @brief Expands distinct STEP knots and multiplicities directly into the owned basis.
 * @param degree Polynomial degree.
 * @param count Number of controls along the axis.
 * @param multiples Positive repetition counts.
 * @param values Strictly increasing knots.
 * @return Active B-spline space for exactly the requested control count.
 */
std::optional<Basis> Space(unsigned degree, std::size_t count, View multiples, View values) {
    const auto size = count + degree + 1;
    if (size > (1u << 18)) {
        return {};
    }
    StepCursor          repeats(multiples);
    std::vector<double> full;
    full.reserve(size);
    const bool valid = Items(values, [&](StepCursor& input) {
        unsigned n;
        double   value;
        if ((!full.empty() && !repeats.Take(",")) || !Number(repeats.Next(), n) || !n ||
            n > degree + 1 || n > size - full.size() || !Number(input.Next(), value) ||
            (!full.empty() && !(full.back() < value))) {
            return false;
        }
        full.insert(full.end(), n, value);
        return true;
    });
    if (!valid || !repeats.Done() || full.size() != size) {
        return {};
    }
    return Basis::Adopt(degree, std::move(full));
}

/**
 * @brief Reads a curve polygon or one rectangular surface array.
 * @param text Group contents.
 * @param surface True for a nested array.
 * @param visit Consumes each scalar with its U and V indices.
 * @return Width and height, zero on invalid or jagged input.
 */
std::pair<std::size_t, std::size_t> Matrix(View text, bool surface, const auto& visit) {
    std::size_t width = 0, height = 0;
    if (!surface) {
        if (!Items(text, [&](StepCursor& item) { return visit(item, width++, 0); })) {
            return {};
        }
        return {width, 1};
    }
    const bool valid = Items(text, [&](StepCursor& column) {
        View fields;
        if (!column.Group(fields)) {
            return false;
        }
        std::size_t count = 0;
        if (!Items(fields, [&](StepCursor& item) { return visit(item, width, count++); })) {
            return false;
        }
        if (width && height != count) {
            return false;
        }
        height = count;
        ++width;
        return true;
    });
    if (!valid) {
        return {};
    }
    return {width, height};
}

/**
 * @brief Resolves control references, validates both knot directions and converts to U-fastest
 * order.
 * @param record Borrowed source record.
 * @param resolve Fetches a Cartesian point with its representation scale.
 * @param budget Remaining allowed controls.
 * @param result Candidate geometry.
 * @return True after creating a complete curve or surface.
 */
bool Build(const Spline& record, const auto& resolve, std::size_t& budget, Geometry& result) {
    StepCursor body(record.main_);
    if (!record.complex_ && (!body.Next().starts_with('\'') || !body.Take(","))) {
        return false;
    }
    const unsigned axes = record.surface_ ? 2 : 1;
    unsigned       degree[2]{};
    for (unsigned i = 0; i < axes; ++i) {
        if (!Number(body.Next(), degree[i]) || !degree[i] || degree[i] > 16 || !body.Take(",")) {
            return false;
        }
    }
    View refs;
    if (!body.Group(refs)) {
        return false;
    }
    for (unsigned i = 0; i < axes + 2; ++i) {
        if (!body.Take(",")) {
            return false;
        }
        const auto flag = body.Next();
        if (!i) {
            if (!flag.starts_with('.') || !flag.ends_with('.')) {
                return false;
            }
        } else if (flag != ".T." && flag != ".F." && flag != ".U.") {
            return false;
        }
    }
    if (record.complex_ ? !body.Done() : !body.Take(",")) {
        return false;
    }
    auto knots = record.complex_ ? StepCursor(record.knots_) : body;
    View repeats[2], values[2];
    for (auto& list : {std::span<View>(repeats, axes), std::span<View>(values, axes)}) {
        for (auto& field : list) {
            if (!knots.Group(field) || !knots.Take(",")) {
                return false;
            }
        }
    }
    const auto spec = knots.Next();
    if (!spec.starts_with('.') || !spec.ends_with('.') || !knots.Done()) {
        return false;
    }
    std::vector<unsigned> indices;
    const auto            size =
        Matrix(refs, record.surface_, [&](StepCursor& item, std::size_t, std::size_t) {
            unsigned id;
            if (indices.size() >= budget || !item.Reference(id)) {
                return false;
            }
            indices.push_back(id);
            return true;
        });
    const auto [nu, nv] = size;
    if (!nu || !nv) {
        return false;
    }
    auto u = Space(degree[0], nu, repeats[0], values[0]);
    if (!u) {
        return false;
    }
    budget -= indices.size();
    std::vector<glm::dvec4> controls(indices.size());
    for (std::size_t j = 0; j < nv; ++j) {
        for (std::size_t i = 0; i < nu; ++i) {
            glm::dvec3 p;
            if (!resolve(indices[i * nv + j], p)) {
                return false;
            }
            controls[j * nu + i] = {p, 1.};
        }
    }
    if (!record.weights_.empty()) {
        const auto weights = Matrix(
            record.weights_, record.surface_, [&](StepCursor& item, std::size_t i, std::size_t j) {
                double w;
                if (i >= nu || j >= nv || !Number(item.Next(), w) || !(w > 0.)) {
                    return false;
                }
                controls[j * nu + i] *= w;
                return true;
            });
        if (weights != size) {
            return false;
        }
    }
    if (!record.surface_) {
        auto curve = Curve::Create(*u, controls);
        if (!curve) {
            return false;
        }
        result.curves_.push_back(std::move(*curve));
        return true;
    }
    auto v = Space(degree[1], nv, repeats[1], values[1]);
    if (!v) {
        return false;
    }
    auto surface = Surface::Nurbs(Tensor{
        {std::move(*u), std::move(*v)},
        std::move(controls)
    });
    if (!surface) {
        return false;
    }
    result.surfaces_.push_back(std::move(surface));
    return true;
}
}

/**
 * @brief Reuses the standalone spline decoder on a referenced support or edge.
 * @param id STEP record identifier.
 * @param surface Select a tensor instead of a curve.
 * @param budget Remaining control point allocation across the file.
 * @param result Private geometry accumulator.
 * @param parameter Require a two-dimensional parameter curve.
 * @return True only when the complete record and all referenced controls resolve.
 */
bool StepSpace::SplineEntity(
    unsigned     id,
    bool         surface,
    std::size_t& budget,
    Geometry&    result,
    bool         parameter) const {
    const auto row = model_.Get(id);
    Spline     entry;
    if (row.type_.empty()) {
        if (!Complex(row.fields_, entry) || entry.surface_ != surface) {
            return false;
        }
    } else {
        if (row.type_ != (surface ? "B_SPLINE_SURFACE_WITH_KNOTS" : "B_SPLINE_CURVE_WITH_KNOTS")) {
            return false;
        }
        entry.main_    = row.fields_;
        entry.surface_ = surface;
    }
    const auto resolve = [&](unsigned key, glm::dvec3& p) {
        if (!parameter) {
            return Point(key, p);
        }
        auto row = model_.Args(key, "CARTESIAN_POINT");
        p.z      = 0.;
        return row.Label() && row.Take("(") && Number(row.Next(), p.x) && row.Take(",") &&
               Number(row.Next(), p.y) && row.Take(")") && row.Done();
    };
    return !(surface && parameter) && Build(entry, resolve, budget, result);
}

/**
 * @brief Routes solids separately from exact standalone STEP splines.
 * @param bytes Entire Part 21 input.
 * @param result Candidate geometry, discarded on any failure.
 * @return Whole-document status.
 */
ReadStatus ReadStep(std::string_view bytes, Geometry& result) {
    if (!WorkScope::Report("reading", 0, bytes.size())) {
        return ReadStatus::CANCELLED;
    }
    if (bytes.find("MANIFOLD_SOLID_BREP") != bytes.npos ||
        bytes.find("FACETED_BREP") != bytes.npos ||
        bytes.find("SHELL_BASED_SURFACE_MODEL") != bytes.npos) {
        StepCursor  probe(bytes);
        std::size_t scanned = 0;
        while (!probe.Done()) {
            if (++scanned % 4096 == 0 && WorkScope::Cancelled()) {
                return ReadStatus::CANCELLED;
            }
            const auto token = probe.Next();
            if (token.empty()) {
                return ReadStatus::INVALID;
            }
            if (token == "MANIFOLD_SOLID_BREP" || token == "FACETED_BREP" ||
                token == "SHELL_BASED_SURFACE_MODEL") {
                return ReadStepBodies(bytes, result);
            }
        }
    }
    StepCursor input(bytes);
    if (!input.Take("ISO-10303-21") || !input.Take(";") || !input.Take("HEADER") ||
        !input.Take(";")) {
        return ReadStatus::INVALID;
    }
    while (!input.Take("ENDSEC")) {
        View fields;
        if (input.Next().empty() || !input.Group(fields) || !input.Take(";")) {
            return ReadStatus::INVALID;
        }
    }
    if (!input.Take(";") || !input.Take("DATA") || !input.Take(";")) {
        return ReadStatus::INVALID;
    }
    Points                                      points, directions;
    Placements                                  placements;
    std::unordered_set<unsigned>                ids;
    std::vector<std::variant<Spline, Analytic>> records;
    while (!input.Take("ENDSEC")) {
        if (ids.size() % 256 == 0 &&
            !WorkScope::Report("reading", bytes.size() - input.Remaining(), bytes.size())) {
            return ReadStatus::CANCELLED;
        }
        if (ids.size() >= kMaxRecords) {
            return ReadStatus::LIMIT;
        }
        unsigned id;
        if (!input.Reference(id) || !input.Take("=") || !ids.insert(id).second) {
            return ReadStatus::INVALID;
        }
        View   fields;
        Spline record;
        if (input.Group(fields)) {
            if (!Complex(fields, record)) {
                return ReadStatus::UNSUPPORTED;
            }
            records.push_back(record);
        } else {
            const auto key = input.Next();
            if (!input.Group(fields)) {
                return ReadStatus::INVALID;
            }
            if (key == "CARTESIAN_POINT" || key == "DIRECTION") {
                glm::dvec3 point(0.);
                if (!Cartesian(fields, point)) {
                    return ReadStatus::INVALID;
                }
                (key == "DIRECTION" ? directions : points).emplace(id, point);
            } else if (key == "AXIS2_PLACEMENT_3D") {
                StepCursor              args(fields);
                std::array<unsigned, 3> frame{};
                if (!args.Next().starts_with('\'')) {
                    return ReadStatus::INVALID;
                }
                for (auto& ref : frame) {
                    if (!args.Take(",") || !args.Reference(ref)) {
                        return ReadStatus::INVALID;
                    }
                }
                if (!args.Done()) {
                    return ReadStatus::INVALID;
                }
                placements.emplace(id, frame);
            } else if (key == "SPHERICAL_SURFACE" || key == "TOROIDAL_SURFACE") {
                const auto kind = key == "SPHERICAL_SURFACE" ? AxialKind::SPHERE : AxialKind::TORUS;
                records.emplace_back(Analytic{kind, fields});
            } else if (key == "B_SPLINE_SURFACE_WITH_KNOTS" || key == "B_SPLINE_CURVE_WITH_KNOTS") {
                record.surface_ = key == "B_SPLINE_SURFACE_WITH_KNOTS";
                record.main_    = fields;
                records.push_back(record);
            } else {
                return ReadStatus::UNSUPPORTED;
            }
        }
        if (!input.Take(";")) {
            return ReadStatus::INVALID;
        }
    }
    if (!input.Take(";") || !input.Take("END-ISO-10303-21") || !input.Take(";") || !input.Done()) {
        return ReadStatus::INVALID;
    }
    const auto resolve = [&points](unsigned id, glm::dvec3& point) {
        const auto it = points.find(id);
        if (it == points.end()) {
            return false;
        }
        point = it->second;
        return true;
    };
    if (!WorkScope::Report("reading", bytes.size(), bytes.size())) {
        return ReadStatus::CANCELLED;
    }
    std::size_t budget = kMaxControls, converted = 0;
    for (const auto& record : records) {
        if (!WorkScope::Report("converting", converted++, records.size())) {
            return ReadStatus::CANCELLED;
        }
        if (const auto* shape = std::get_if<Analytic>(&record)) {
            auto surface = Axial(*shape, points, directions, placements);
            if (!surface) {
                return ReadStatus::INVALID;
            }
            result.surfaces_.push_back(std::move(surface));
        } else if (!Build(std::get<Spline>(record), resolve, budget, result)) {
            return ReadStatus::INVALID;
        }
    }
    if (!WorkScope::Report("converting", converted, records.size()) || WorkScope::Cancelled()) {
        return ReadStatus::CANCELLED;
    }
    return ReadStatus::SUCCESS;
}
}

}
