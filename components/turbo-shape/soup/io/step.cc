/**
 * @file step.cc
 * @brief STEP Part 21 polygon loops, circular edges and analytic solid discretization.
 */

#include "codec.h"

#include <map>
#include <numbers>

namespace XOS::TS::Detail::Model {

namespace {

/**
 * @brief Stores only views into an immutable Part 21 exchange document.
 */
struct Entity {
    /**
     * @brief Unqualified entity name and ordered top-level argument list.
     */
    Text              type_;
    std::vector<Text> args_;
};

/**
 * @brief Strips insignificant exchange-file whitespace.
 * @param field Borrowed field.
 * @return Trimmed view.
 */
Text Trim(Text field) {
    constexpr Text kSpace = " \t\r\n";
    field.remove_prefix(std::min(field.size(), field.find_first_not_of(kSpace)));
    return field.substr(0, field.find_last_not_of(kSpace) + 1);
}

/**
 * @brief Splits a list while respecting nested tuples and quoted STEP strings.
 * @param tuple Parenthesized sequence.
 * @return Individual borrowed elements.
 */
std::vector<Text> Fields(Text tuple) {
    Check(tuple.starts_with('(') && tuple.ends_with(')'), "Expected STEP tuple");
    tuple.remove_prefix(1);
    tuple.remove_suffix(1);
    std::vector<Text> fields;
    size_t            first = 0, depth = 0;
    bool              quoted = false;
    for (size_t i = 0; i < tuple.size(); ++i) {
        const auto c = tuple[i];
        if (c == '\'') {
            quoted = !quoted;
        }
        if (quoted) {
            continue;
        }
        if (c == '(') {
            ++depth;
        }
        if (c == ')') {
            Check(depth > 0);
            --depth;
        }
        if (c == ',' && !depth) {
            fields.push_back(Trim(tuple.substr(first, i - first)));
            first = i + 1;
        }
    }
    Check(!quoted && !depth);
    if (first < tuple.size()) {
        fields.push_back(Trim(tuple.substr(first)));
    }
    return fields;
}

/**
 * @brief Resolves the integer component of an exchange-file instance name.
 * @param ref Reference starting with a hash.
 * @return Entity identifier.
 */
uint32_t Id(Text ref) {
    Check(ref.starts_with('#'), "Expected STEP reference");
    return Number<uint32_t>(ref.substr(1));
}

/**
 * @brief Resolves an explicit logical orientation without guessing unknown values.
 * @param token Encoded Boolean.
 * @return True for positive orientation.
 */
bool Sense(Text token) {
    Check(token == ".T." || token == ".F.");
    return token == ".T.";
}

/**
 * @brief Tessellates supported exact surfaces after resolving all forward references.
 */
class Reader final {
public:

    /**
     * @brief Borrows a private destination with validated tessellation settings.
     * @param mesh Output data.
     */
    explicit Reader(Geometry& mesh) : mesh_(mesh) {
    }

    /**
     * @brief Parses the data section and rejects unsupported surface trims as a unit.
     * @param bytes Complete Part 21 file.
     */
    void Run(Text bytes) {
        Check(
            bytes.find("ISO-10303-21;") != Text::npos &&
                bytes.find("END-ISO-10303-21;") != Text::npos,
            "Expected a complete STEP exchange file");
        const auto data = bytes.find("DATA;");
        Check(data != Text::npos);
        bytes.remove_prefix(data + 5);
        while (true) {
            bytes = Trim(bytes);
            if (bytes.starts_with("ENDSEC;")) {
                break;
            }
            if (bytes.starts_with("/*")) {
                const auto end = bytes.find("*/");
                Check(end != Text::npos);
                bytes.remove_prefix(end + 2);
                continue;
            }
            Check(bytes.starts_with('#'), "Malformed STEP record");
            size_t end    = 0;
            bool   quoted = false;
            for (; end < bytes.size(); ++end) {
                if (bytes[end] == '\'') {
                    quoted = !quoted;
                }
                if (!quoted && bytes[end] == ';') {
                    break;
                }
            }
            Check(end < bytes.size());
            auto record = Trim(bytes.substr(0, end));
            bytes.remove_prefix(end + 1);
            const auto key  = Id(Trim(Take(record, '=')));
            record          = Trim(record);
            const auto left = record.find('(');
            Check(left != Text::npos);
            const auto type = Trim(record.substr(0, left));
            Check(!entities_.contains(key) && entities_.size() < mesh_.limits_.max_elements_);
            entities_.emplace(key, Entity{type, Fields(record.substr(left))});
        }
        bool faces = false;
        for (const auto& [key, e] : entities_) {
            if (e.type_ == "ADVANCED_FACE" || e.type_ == "FACE_SURFACE" || e.type_ == "FACE") {
                Face(e);
                faces = true;
            } else if (e.type_ == "TRIANGULATED_FACE" || e.type_ == "TRIANGULATED_FACE_SET") {
                Tessellated(e);
                faces = true;
            } else if (
                e.type_ == "BOOLEAN_RESULT" || e.type_ == "MAPPED_ITEM" ||
                e.type_ == "ORIENTED_FACE" || e.type_ == "BREP_WITH_VOIDS") {
                throw std::invalid_argument("Unsupported STEP assembly or solid operation");
            }
        }
        const bool boundaries = faces;
        for (const auto& [key, e] : entities_) {
            if (e.type_ == "RIGHT_CIRCULAR_CYLINDER" || e.type_ == "SPHERE") {
                Check(!boundaries, "Mixed STEP representations");
                Solid(e);
                faces = true;
            }
        }
        if (!faces) {
            for (const auto& [key, e] : entities_) {
                if (e.type_ == "POLY_LOOP") {
                    Polygon(e, true);
                }
            }
        }
    }

private:

    /**
     * @brief Retrieves an existing entity of a required type.
     * @param ref Entity reference.
     * @param type Optional expected entity type.
     * @return Borrowed entity.
     */
    const Entity& Get(Text ref, Text type = {}) const {
        const auto& value = entities_.at(Id(ref));
        Check(type.empty() || value.type_ == type, "Unexpected STEP entity");
        return value;
    }

    /**
     * @brief Decodes a finite 3D point or axis direction.
     * @param ref STEP entity reference.
     * @param type Required point or direction kind.
     * @return Three model-space components.
     */
    glm::dvec3 Point(Text ref, Text type = "CARTESIAN_POINT") const {
        const auto fields = Fields(Get(ref, type).args_.at(1));
        Check(fields.size() == 3);
        return {Number<double>(fields[0]), Number<double>(fields[1]), Number<double>(fields[2])};
    }

    /**
     * @brief Adds shared coordinates once, keeping different analytic edges watertight.
     * @param point Computed point in model coordinates.
     * @return Soup vertex identifier.
     */
    uint32_t Add(const glm::dvec3& point) {
        const glm::vec3 p = point;
        Check(std::isfinite(p.x) && std::isfinite(p.y) && std::isfinite(p.z));
        const auto [it, fresh] =
            ids_.try_emplace(std::array<float, 3>{p.x, p.y, p.z}, mesh_.points_.size());
        if (fresh) {
            mesh_.Add(p);
        }
        return it->second;
    }

    /**
     * @brief Builds a right-handed orthonormal frame for a circle or cylinder.
     * @param ref Axis placement.
     * @return Basis columns and translation.
     */
    glm::dmat4 Frame(Text ref) const {
        const auto& e = Get(ref);
        Check(e.type_ == "AXIS1_PLACEMENT" || e.type_ == "AXIS2_PLACEMENT_3D");
        const auto origin = Point(e.args_.at(1));
        const auto z      = e.args_.at(2) == "$" ? glm::dvec3(0, 0, 1)
                                                 : glm::normalize(Point(e.args_[2], "DIRECTION"));
        auto       x      = std::abs(z.x) < .9 ? glm::dvec3(1, 0, 0) : glm::dvec3(0, 1, 0);
        if (e.args_.size() > 3 && e.args_[3] != "$") {
            x = Point(e.args_[3], "DIRECTION");
        }
        const auto y = glm::normalize(glm::cross(z, x));
        x            = glm::cross(y, z);
        Check(std::isfinite(x.x));
        return {glm::dvec4(x, 0), glm::dvec4(y, 0), glm::dvec4(z, 0), glm::dvec4(origin, 1)};
    }

    /**
     * @brief Uses a stable half-angle sagitta bound as well as an angular step limit.
     * @param radius Positive curve radius.
     * @param arc Absolute sweep in radians.
     * @return Required interval count without silently reducing precision.
     */
    size_t Segments(double radius, double arc) const {
        const auto& options = mesh_.limits_;
        Check(radius > 0 && arc > 0 && std::isfinite(radius));
        const auto step = std::min(
            options.angular_tolerance_,
            4 * std::asin(std::sqrt(std::min(1., options.chord_tolerance_ / (2 * radius)))));
        const auto n = std::ceil(arc / std::min(step, std::numbers::pi / 2));
        Check(
            n > 0 && n <= options.max_segments_ && n <= options.max_elements_,
            "STEP tessellation budget exceeded");
        return size_t(n);
    }

    /**
     * @brief Adds a complete ordered face, rejecting repeated or collapsed boundary samples.
     * @param ids Input ordered vertices.
     * @param forward Keep input winding.
     */
    void Ring(std::vector<uint32_t>& ids, bool forward) {
        if (ids.size() > 1 && ids.back() == ids.front()) {
            ids.pop_back();
        }
        Check(ids.size() >= 3 && mesh_.indices_.size() + ids.size() <= mesh_.limits_.max_elements_);
        if (!forward) {
            std::reverse(ids.begin(), ids.end());
        }
        mesh_.sizes_.push_back(ids.size());
        mesh_.indices_.insert(mesh_.indices_.end(), ids.begin(), ids.end());
    }

    /**
     * @brief Converts explicit polygon boundaries without changing their degree.
     * @param loop Source poly loop.
     * @param forward Requested boundary orientation.
     */
    void Polygon(const Entity& loop, bool forward) {
        std::vector<uint32_t> ids;
        for (auto ref : Fields(loop.args_.at(1))) {
            ids.push_back(Add(Point(ref)));
        }
        Ring(ids, forward);
    }

    /**
     * @brief Computes one shared ordered edge with exact source endpoints.
     * @param e EDGE_CURVE record.
     * @return Polyline including both ends, identical across neighboring faces.
     */
    std::vector<uint32_t> Edge(const Entity& e) {
        const auto a     = Point(Get(e.args_.at(1), "VERTEX_POINT").args_.at(1));
        const auto b     = Point(Get(e.args_.at(2), "VERTEX_POINT").args_.at(1));
        auto       curve = &Get(e.args_.at(3));
        if (curve->type_ == "SURFACE_CURVE" || curve->type_ == "SEAM_CURVE") {
            curve = &Get(curve->args_.at(1));
        }
        std::vector<uint32_t> ids{Add(a)};
        if (curve->type_ == "CIRCLE") {
            const auto frame = Frame(curve->args_.at(1));
            const auto r     = Number<double>(curve->args_.at(2));
            const auto angle = [&](const glm::dvec3& p) {
                const auto d = p - glm::dvec3(frame[3]);
                Check(
                    std::abs(glm::length(d) - r) <= mesh_.limits_.chord_tolerance_ &&
                    std::abs(glm::dot(d, glm::dvec3(frame[2]))) <= mesh_.limits_.chord_tolerance_);
                return std::atan2(
                    glm::dot(d, glm::dvec3(frame[1])), glm::dot(d, glm::dvec3(frame[0])));
            };
            const double first = angle(a);
            double       sweep = angle(b) - first;
            if (Sense(e.args_.at(4))) {
                if (sweep <= 0) {
                    sweep += 2 * std::numbers::pi;
                }
            } else if (sweep >= 0) {
                sweep -= 2 * std::numbers::pi;
            }
            const auto n = Segments(r, std::abs(sweep));
            for (size_t i = 1; i < n; ++i) {
                const auto u = first + sweep * i / n;
                ids.push_back(
                    Add(glm::dvec3(frame * glm::dvec4(r * std::cos(u), r * std::sin(u), 0, 1))));
            }
        } else {
            Check(curve->type_ == "LINE", "Unsupported STEP trim curve");
        }
        ids.push_back(Add(b));
        return ids;
    }

    /**
     * @brief Discretizes trimmed planes or a cylindrical strip bounded by two matched arcs.
     * @param face Source face definition.
     */
    void Face(const Entity& face) {
        const auto  bounds   = Fields(face.args_.at(1));
        const auto* surface  = face.type_ == "FACE" ? nullptr : &Get(face.args_.at(2));
        const bool  cylinder = surface && surface->type_ == "CYLINDRICAL_SURFACE";
        Check(!surface || surface->type_ == "PLANE" || cylinder, "Unsupported STEP surface");
        Check(
            bounds.size() == 1 || (cylinder && bounds.size() == 2), "Unsupported STEP face bounds");
        std::vector<std::vector<uint32_t>> arcs;
        for (const auto ref : bounds) {
            const auto& bound = Get(ref);
            Check(bound.type_ == "FACE_OUTER_BOUND" || bound.type_ == "FACE_BOUND");
            const auto& loop    = Get(bound.args_.at(1));
            const bool  forward = Sense(bound.args_.at(2));
            if (loop.type_ == "POLY_LOOP") {
                Check(!cylinder);
                Polygon(loop, forward);
                return;
            }
            Check(loop.type_ == "EDGE_LOOP", "Unsupported STEP loop");
            std::vector<uint32_t> ids;
            for (const auto item : Fields(loop.args_.at(1))) {
                const auto& side    = Get(item, "ORIENTED_EDGE");
                const auto  edge    = side.args_.at(3);
                auto [it, inserted] = paths_.try_emplace(Id(edge));
                if (inserted) {
                    it->second = Edge(Get(edge, "EDGE_CURVE"));
                }
                auto path = it->second;
                if (!Sense(side.args_.at(4))) {
                    std::reverse(path.begin(), path.end());
                }
                if (!ids.empty()) {
                    Check(ids.back() == path.front(), "Disconnected STEP loop");
                    ids.pop_back();
                }
                Check(ids.size() + path.size() <= mesh_.limits_.max_elements_);
                ids.insert(ids.end(), path.begin(), path.end());
                if (cylinder && path.size() > 2) {
                    if (!forward) {
                        std::reverse(path.begin(), path.end());
                    }
                    arcs.push_back(std::move(path));
                }
            }
            Check(!ids.empty() && ids.front() == ids.back(), "Unclosed STEP boundary");
            if (!cylinder) {
                Ring(ids, forward);
            }
        }
        if (cylinder) {
            Check(
                arcs.size() == 2 && arcs[0].size() == arcs[1].size(),
                "Unsupported cylindrical trim");
            auto& a = arcs[0];
            auto& b = arcs[1];
            std::reverse(b.begin(), b.end());
            const auto frame  = Frame(surface->args_.at(1));
            const auto axis   = glm::dvec3(frame[2]);
            const auto radius = Number<double>(surface->args_.at(2));
            for (size_t i = 0; i < a.size(); ++i) {
                const auto p      = glm::dvec3(mesh_.points_.at(a[i])),
                           q      = glm::dvec3(mesh_.points_.at(b[i]));
                const auto radial = glm::cross(p - glm::dvec3(frame[3]), axis);
                Check(
                    glm::length(glm::cross(q - p, axis)) <= mesh_.limits_.chord_tolerance_ &&
                        std::abs(glm::length(radial) - radius) <= mesh_.limits_.chord_tolerance_,
                    "Incompatible STEP cylinder trims");
                if (i) {
                    mesh_.Triangle(a[i - 1], a[i], b[i]);
                    mesh_.Triangle(a[i - 1], b[i], b[i - 1]);
                }
            }
        }
    }

    /**
     * @brief Converts exact cylinder and sphere primitives to closed triangle surfaces.
     * @param solid Source primitive.
     */
    void Solid(const Entity& solid) {
        const bool   sphere = solid.type_ == "SPHERE";
        const auto   radius = Number<double>(solid.args_.at(sphere ? 1 : 3));
        const double height = sphere ? 2 * radius : Number<double>(solid.args_.at(2));
        auto         frame  = sphere ? glm::dmat4(1) : Frame(solid.args_.at(1));
        if (sphere) {
            frame[3] = glm::dvec4(Point(solid.args_.at(2)), 1);
        }
        const size_t n    = Segments(sphere ? 2 * radius : radius, 2 * std::numbers::pi);
        const size_t rows = sphere ? Segments(2 * radius, std::numbers::pi) - 1 : 2;
        Check(height > 0 && rows && n <= mesh_.limits_.max_elements_ / rows / 6);
        const auto point = [&](double x, double y, double z) {
            return Add(glm::dvec3(frame * glm::dvec4(x, y, z, 1)));
        };
        const auto bottom = point(0, 0, sphere ? -radius : 0),
                   top    = point(0, 0, sphere ? radius : height);
        std::vector<uint32_t> last(n), ring(n);
        for (size_t j = 0; j < rows; ++j) {
            const double latitude = std::numbers::pi * ((j + 1.) / (rows + 1.) - .5);
            const double z        = sphere ? radius * std::sin(latitude) : height * j;
            const auto   radial   = sphere ? radius * std::cos(latitude) : radius;
            for (size_t i = 0; i < n; ++i) {
                const double u = 2 * std::numbers::pi * i / n;
                ring[i]        = point(radial * std::cos(u), radial * std::sin(u), z);
            }
            for (size_t i = 0; i < n; ++i) {
                const auto k = (i + 1) % n;
                if (!j) {
                    mesh_.Triangle(bottom, ring[k], ring[i]);
                } else {
                    mesh_.Triangle(last[i], last[k], ring[k]);
                    mesh_.Triangle(last[i], ring[k], ring[i]);
                }
                if (j + 1 == rows) {
                    mesh_.Triangle(top, ring[i], ring[k]);
                }
            }
            last.swap(ring);
        }
    }

    /**
     * @brief Decodes one-based triangle lists with an optional point-number remapping table.
     * @param e Tessellated STEP face.
     */
    void Tessellated(const Entity& e) {
        Check(e.args_.size() >= 5);
        const auto& coords = Get(e.args_.at(1));
        Check(coords.type_ == "COORDINATES_LIST" || coords.type_ == "CARTESIAN_POINT_LIST_3D");
        std::vector<uint32_t> local, remap;
        for (auto row : Fields(coords.args_.back())) {
            const auto p = Fields(row);
            Check(p.size() == 3);
            local.push_back(
                Add({Number<double>(p[0]), Number<double>(p[1]), Number<double>(p[2])}));
        }
        if (e.type_ == "TRIANGULATED_FACE") {
            for (auto ref : Fields(e.args_.at(e.args_.size() - 2))) {
                remap.push_back(local.at(Number<uint32_t>(ref) - 1));
            }
        }
        const auto& ids  = remap.empty() ? local : remap;
        const auto  id   = [&](Text token) { return ids.at(Number<uint32_t>(token) - 1); };
        const auto  rows = e.type_ == "TRIANGULATED_FACE" ? e.args_.back() : e.args_.at(4);
        for (auto row : Fields(rows)) {
            const auto t = Fields(row);
            Check(t.size() == 3);
            mesh_.Triangle(id(t[0]), id(t[1]), id(t[2]));
        }
    }

    /**
     * @brief Borrowed output and per-file forward reference tables.
     */
    Geometry&                                 mesh_;
    std::map<uint32_t, Entity>                entities_;
    std::map<std::array<float, 3>, uint32_t>  ids_;
    std::map<uint32_t, std::vector<uint32_t>> paths_;
};

}

/**
 * @brief Validates STEP tessellation controls and processes one bounded document.
 * @param bytes STEP exchange file.
 * @param format Read-only STEP selector.
 * @param mesh Private model destination and precision controls.
 */
void LoadStep(Text bytes, SoupFormat format, Geometry& mesh) {
    static_cast<void>(format);
    const auto& options = mesh.limits_;
    Check(
        std::isfinite(options.chord_tolerance_) && options.chord_tolerance_ > 0 &&
            std::isfinite(options.angular_tolerance_) && options.angular_tolerance_ > 0 &&
            options.max_segments_ > 0,
        "Invalid STEP precision");
    Reader(mesh).Run(bytes);
}

}
