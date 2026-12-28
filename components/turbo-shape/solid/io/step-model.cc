/**
 * @file step-model.cc
 * @brief Resolves forward references, SI prefixes and conversion-based STEP length units.
 * @details C++20 adaptation of SolidCore geometry. See solid/NOTICE.
 */

#include "step-model.h"

#include "solid/runtime/work-scope.h"

#include <algorithm>

namespace XOS::TS::Solid {

namespace Detail {
namespace {
using View = std::string_view;

/**
 * @brief Resolves the scale of a prefixed SI metre in millimeters.
 * @param prefix STEP enumeration or omitted prefix.
 * @return Positive scale or zero for an unknown prefix.
 */
double UnitPrefix(View prefix) noexcept {
    constexpr std::pair<View, double> kScales[] = {
        {  ".EXA.",  1e21},
        { ".PETA.",  1e18},
        { ".TERA.",  1e15},
        { ".GIGA.",  1e12},
        { ".MEGA.",   1e9},
        { ".KILO.",   1e6},
        {".HECTO.",   1e5},
        { ".DECA.",   1e4},
        {      "$",   1e3},
        { ".DECI.",   1e2},
        {".CENTI.",   10.},
        {".MILLI.",    1.},
        {".MICRO.",  1e-3},
        { ".NANO.",  1e-6},
        { ".PICO.",  1e-9},
        {".FEMTO.", 1e-12},
        { ".ATTO.", 1e-15}
    };
    for (const auto& [name, value] : kScales) {
        if (name == prefix) {
            return value;
        }
    }
    return 0.;
}

/**
 * @brief Follows a bounded chain of SI or conversion-based length or angle declarations.
 * @param model Borrowed record table.
 * @param id Initial unit identifier.
 * @param angular Resolve a plane angle to radians instead of a length to millimeters.
 * @return Conversion factor or zero for invalid or cyclic conversions.
 */
double UnitScale(const StepModel& model, unsigned id, bool angular) noexcept {
    double factor = 1.;
    for (unsigned depth = 0; depth <= 4; ++depth) {
        const auto unit = model.Get(id);
        View       args;
        if (!unit.Part(angular ? "PLANE_ANGLE_UNIT" : "LENGTH_UNIT", args)) {
            return 0.;
        }
        if (unit.Part("SI_UNIT", args)) {
            StepCursor fields(args);
            const auto scale = UnitPrefix(fields.Next());
            return fields.Take(",") && fields.Take(angular ? ".RADIAN." : ".METRE.") &&
                           fields.Done()
                       ? factor * (angular ? scale / 1000. : scale)
                       : 0.;
        }
        if (!unit.Part("CONVERSION_BASED_UNIT", args)) {
            return 0.;
        }
        StepCursor conversion(args);
        unsigned   measure;
        if (!conversion.Label() || !conversion.Reference(measure) || !conversion.Done()) {
            return 0.;
        }
        const auto value = model.Get(measure);
        if (!value.Part(
                angular ? "PLANE_ANGLE_MEASURE_WITH_UNIT" : "LENGTH_MEASURE_WITH_UNIT", args) &&
            !value.Part("MEASURE_WITH_UNIT", args)) {
            return 0.;
        }
        StepCursor relation(args);
        double     quantity;
        if (!(relation.Take(angular ? "PLANE_ANGLE_MEASURE" : "LENGTH_MEASURE") ||
              relation.Take(
                  angular ? "POSITIVE_PLANE_ANGLE_MEASURE" : "POSITIVE_LENGTH_MEASURE")) ||
            !relation.Take("(") || !Number(relation.Next(), quantity) || !(quantity > 0.) ||
            !relation.Take(")") || !relation.Link(id) || !relation.Done()) {
            return 0.;
        }
        factor *= quantity;
    }
    return 0.;
}

/**
 * @brief Resolves a context's distance uncertainty independently of the coordinate units.
 * @param model Borrowed STEP records.
 * @param context Representation containing the ordered uncertainty references.
 * @param scale Millimeters per model length for a missing explicit unit.
 * @return Last applicable positive distance in millimeters or zero for absent metadata.
 */
double
DistanceUncertainty(const StepModel& model, const StepRecord& context, double scale) noexcept {
    View items, fields;
    if (!context.Part("GLOBAL_UNCERTAINTY_ASSIGNED_CONTEXT", fields) ||
        !StepCursor(fields).Group(items)) {
        return 0.;
    }
    StepCursor list(items);
    double     result = 0.;
    do {
        unsigned id, unit;
        if (!list.Reference(id)) {
            break;
        }
        auto   value = model.Args(id, "UNCERTAINTY_MEASURE_WITH_UNIT");
        double number;
        if (!(value.Take("LENGTH_MEASURE") || value.Take("POSITIVE_LENGTH_MEASURE")) ||
            !value.Take("(") || !Number(value.Next(), number) || !value.Take(")")) {
            continue;
        }
        double factor = scale;
        if (value.Link(unit)) {
            const auto entry = model.Get(unit);
            if (entry.Part("PLANE_ANGLE_UNIT", fields) || entry.Part("SOLID_ANGLE_UNIT", fields)) {
                continue;
            }
            if (const auto length = UnitScale(model, unit, false); length > 0.) {
                factor = length;
            }
        }
        const auto mm = number * factor;
        result        = std::isfinite(mm) && mm > 0. ? mm : 0.;
    } while (list.Take(","));
    return result;
}

/**
 * @brief Resolves the length unit of one three-dimensional representation.
 * @param model Borrowed exchange.
 * @param id Geometric context reference.
 * @param angle Radians per source angle, defaulting to one if unspecified.
 * @return Source-to-millimeter scale, zero when the units conflict.
 */
double Scale(const StepModel& model, unsigned id, double& angle) noexcept {
    angle               = 1.;
    bool       hasAngle = false;
    const auto context  = model.Get(id);
    View       args, units;
    if (!context.Part("GEOMETRIC_REPRESENTATION_CONTEXT", args)) {
        return 0.;
    }
    StepCursor dimension(args);
    if (!dimension.Take("3") || !dimension.Done()) {
        return 0.;
    }
    if (!context.Part("GLOBAL_UNIT_ASSIGNED_CONTEXT", args)) {
        return context.fields_.find("GLOBAL_UNIT_ASSIGNED_CONTEXT") == View::npos ? 1. : 0.;
    }
    StepCursor fields(args);
    if (!fields.Group(units) || !fields.Done()) {
        return 0.;
    }
    StepCursor list(units);
    double     scale = 0.;
    do {
        unsigned unit;
        if (!list.Reference(unit)) {
            return 0.;
        }
        const auto record = model.Get(unit);
        if (record.Part("LENGTH_UNIT", args)) {
            if (scale != 0. ||
                !((scale = UnitScale(model, unit, false)) > 0. && std::isfinite(scale))) {
                return 0.;
            }
        } else if (record.Part("PLANE_ANGLE_UNIT", args)) {
            angle = UnitScale(model, unit, true);
            if (hasAngle || !(angle > 0. && std::isfinite(angle))) {
                return 0.;
            }
            hasAngle = true;
        } else if (!record.Part("SOLID_ANGLE_UNIT", args)) {
            return 0.;
        }
    } while (list.Take(","));
    return list.Done() ? scale : 0.;
}

/**
 * @brief Distinguishes solid roots from placements and representation metadata.
 * @param type STEP simple entity name.
 * @return True for an indexed solid or surface model.
 */
bool Root(View type) noexcept {
    return type == "MANIFOLD_SOLID_BREP" || type == "FACETED_BREP" ||
           type == "SHELL_BASED_SURFACE_MODEL" || type == "GEOMETRIC_SET" ||
           type == "GEOMETRIC_CURVE_SET";
}
}

/**
 * @brief Retrieves attributes by component name, including components with empty lists.
 * @param key Entity name.
 * @param args Output attributes.
 * @return True for exactly one requested component.
 */
bool StepRecord::Part(View key, View& args) const noexcept {
    if (!type_.empty()) {
        if (type_ != key) {
            return false;
        }
        args = fields_;
        return true;
    }
    StepCursor cursor(fields_);
    bool       found = false;
    while (!cursor.Done()) {
        const auto part = cursor.Next();
        View       value;
        if (part.empty() || !cursor.Group(value)) {
            return false;
        }
        if (part == key) {
            if (found) {
                return false;
            }
            args  = value;
            found = true;
        }
    }
    return found;
}

/**
 * @brief Returns a borrowed record without inserting missing references.
 * @param id STEP identifier.
 * @return Descriptor or empty views.
 */
StepRecord StepModel::Get(unsigned id) const noexcept {
    const auto it = records_.find(id);
    return it == records_.end() ? StepRecord{} : it->second;
}

/**
 * @brief Opens a type-checked record.
 * @param id Identifier to resolve.
 * @param type Required simple entity type.
 * @return A scanner over the record's arguments or an empty range.
 */
StepCursor StepModel::Args(unsigned id, View type) const noexcept {
    const auto row = Get(id);
    return StepCursor(row.type_ == type ? row.fields_ : View{});
}

/**
 * @brief Reads each representation's members once, rejecting ambiguous unit assignments.
 * @param representations Identifiers of shape representations.
 * @param assembly Product graph destination or null for independent roots.
 * @return Success for a complete set of independent roots.
 */
ReadStatus StepModel::Resolve(std::span<const unsigned> representations, Assembly* assembly) {
    std::unordered_map<unsigned, double>     scales;
    std::unordered_map<unsigned, glm::dvec3> factors, contexts;
    for (const auto rep : representations) {
        StepCursor fields(Get(rep).fields_);
        View       items;
        unsigned   context;
        if (!fields.Label() || !fields.Group(items) || !fields.Link(context) || !fields.Done()) {
            return ReadStatus::INVALID;
        }
        const auto [it, fresh] = contexts.try_emplace(context, 0.);
        if (fresh) {
            it->second.x = Scale(*this, context, it->second.y);
            it->second.z = DistanceUncertainty(*this, Get(context), it->second.x);
        }
        if (!(it->second.x > 0.)) {
            return ReadStatus::UNSUPPORTED;
        }
        if (assembly) {
            scales.emplace(rep, it->second.x);
        }
        StepCursor list(items);
        do {
            unsigned item;
            if (!list.Reference(item)) {
                return ReadStatus::INVALID;
            }
            const auto type = Get(item).type_;
            if (type == "AXIS2_PLACEMENT_3D" || (assembly && type == "MAPPED_ITEM")) {
                continue;
            }
            if (!Root(type)) {
                return ReadStatus::UNSUPPORTED;
            }
            const auto [fit, added] = factors.emplace(item, it->second);
            fit->second.z           = std::max(fit->second.z, it->second.z);
            if (!added && glm::dvec2(fit->second) != glm::dvec2(it->second)) {
                return ReadStatus::INVALID;
            }
        } while (list.Take(","));
        if (!list.Done()) {
            return ReadStatus::INVALID;
        }
    }
    for (auto& [id, scale] : roots_) {
        const auto type = Get(id).type_;
        if ((type == "GEOMETRIC_SET" || type == "GEOMETRIC_CURVE_SET") &&
            (assembly || representations.empty())) {
            return ReadStatus::UNSUPPORTED;
        }
        if (representations.empty()) {
            scale = 1.;
        } else if (const auto it = factors.find(id); it != factors.end()) {
            scale = it->second.x;
            if (it->second.z > 0.) {
                uncertainty_.emplace(id, it->second.z);
            }
            if (it->second.y != 1.) {
                angles_.emplace(id, it->second.y);
            }
        } else {
            return ReadStatus::INVALID;
        }
    }
    if (roots_.empty() || (assembly && !open_shells_.empty())) {
        return ReadStatus::UNSUPPORTED;
    }
    return assembly ? Products(scales, *assembly) : ReadStatus::SUCCESS;
}

/**
 * @brief Scans a single data section with unique IDs and bounded balanced argument lists.
 * @param bytes Complete file, borrowed throughout the read.
 * @param assembly Candidate product structure for instanced solids.
 * @return Whole-table status or an unsupported representation diagnostic.
 */
ReadStatus StepModel::Parse(View bytes, Assembly& assembly) {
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
    records_.reserve(std::min(kMaxRecords, bytes.size() / 48));
    bool                  instanced = false, linked = false;
    unsigned              products = 0;
    std::vector<unsigned> representations;
    while (!input.Take("ENDSEC")) {
        if (records_.size() % 256 == 0 &&
            !WorkScope::Report("reading", bytes.size() - input.Remaining(), bytes.size())) {
            return ReadStatus::CANCELLED;
        }
        if (records_.size() >= kMaxRecords) {
            return ReadStatus::LIMIT;
        }
        unsigned id;
        if (!input.Reference(id) || !input.Take("=")) {
            return ReadStatus::INVALID;
        }
        StepRecord row;
        if (!input.Group(row.fields_)) {
            row.type_ = input.Next();
            if (row.type_.empty() || !input.Group(row.fields_)) {
                return ReadStatus::INVALID;
            }
        }
        if (!input.Take(";") || !records_.emplace(id, row).second) {
            return ReadStatus::INVALID;
        }
        const auto type = row.type_;
        View       spline;
        if (type == "SPHERICAL_SURFACE" || type == "TOROIDAL_SURFACE" ||
            type == "CYLINDRICAL_SURFACE" || type == "CONICAL_SURFACE" ||
            type == "B_SPLINE_SURFACE_WITH_KNOTS" ||
            (type.empty() && row.Part("B_SPLINE_SURFACE_WITH_KNOTS", spline))) {
            patches_.push_back(id);
        } else if (Root(type)) {
            roots_.emplace_back(id, 1.);
        } else if (
            type == "ADVANCED_BREP_SHAPE_REPRESENTATION" ||
            type == "FACETED_BREP_SHAPE_REPRESENTATION" ||
            type == "MANIFOLD_SURFACE_SHAPE_REPRESENTATION" || type == "SHAPE_REPRESENTATION") {
            representations.push_back(id);
        } else if (
            type == "PRODUCT_DEFINITION" ||
            type == "PRODUCT_DEFINITION_WITH_ASSOCIATED_DOCUMENTS") {
            ++products;
        } else if (type == "SHAPE_REPRESENTATION_RELATIONSHIP") {
            linked = true;
        } else if (type == "OPEN_SHELL" || type == "ORIENTED_OPEN_SHELL") {
            open_shells_.push_back(id);
        } else if (
            type == "MAPPED_ITEM" || type == "NEXT_ASSEMBLY_USAGE_OCCURRENCE" ||
            type == "ASSEMBLY_COMPONENT_USAGE" || type == "SPECIFIED_HIGHER_USAGE_OCCURRENCE" ||
            type == "ITEM_DEFINED_TRANSFORMATION" ||
            type == "CONTEXT_DEPENDENT_SHAPE_REPRESENTATION" ||
            type == "REPRESENTATION_RELATIONSHIP_WITH_TRANSFORMATION" ||
            (type.empty() && row.Part("REPRESENTATION_RELATIONSHIP_WITH_TRANSFORMATION", spline))) {
            instanced = true;
        } else if (
            type == "SURFACE_OF_REVOLUTION" || type == "SURFACE_OF_LINEAR_EXTRUSION" ||
            type == "BREP_WITH_VOIDS" || type == "TESSELLATED_SOLID" || type == "CSG_SOLID" ||
            type == "SHELL_BASED_WIREFRAME_MODEL") {
            return ReadStatus::UNSUPPORTED;
        }
    }
    if (!input.Take(";") || !input.Take("END-ISO-10303-21") || !input.Take(";") || !input.Done()) {
        return ReadStatus::INVALID;
    }
    /*
     * Preserve independent named parts even if they have no children.
     * A standalone body with a direct B-rep representation needs no graph.
     */
    const bool named = products && (linked || products > 1) && open_shells_.empty();
    return Resolve(representations, instanced || named ? &assembly : nullptr);
}
}

}
