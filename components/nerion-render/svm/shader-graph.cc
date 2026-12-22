/**
 * @file shader-graph.cc
 * @brief Validate typed material connections and publish dense immutable programs.
 */

#include "../shader/shader-graph.h"
#include "material.h"
#include "world-cache.h"
#include "group-builder.h"
#include "scalar-math.h"
#include "nodes/bake.h"
#include "nodes/expression.h"

#include "../../../common/json/nlohmann/json.hpp"

#include <algorithm>
#include <array>
#include <atomic>
#include <bit>
#include <cmath>
#include <stdexcept>
#include <limits>
#include <unordered_set>
#include <type_traits>

namespace XOS::Nerion {
namespace {

/**
 * @brief Catalog metadata is parsed once. It is never copied into individual graphs.
 */
using Json = nlohmann::json;

/**
 * @brief Borrow the immutable schema compiled into this build.
 * @return Node records indexed by operator names.
 */
const Json& Schema() {
    static const auto kSchema = Json::parse(ShaderGraph::Catalog());
    return kSchema;
}

/**
 * @brief Resolve a socket or property, preserving its name in diagnostics.
 * @param node Node whose schema is selected.
 * @param group Inputs, outputs or properties.
 * @param name Identifier within the selected group.
 * @return Catalog entry valid for the library lifetime.
 * @throws std::invalid_argument For an unknown identifier.
 */
const Json& Lookup(const ShaderNode& node, const char* group, std::string_view name) {
    const auto& records = Schema().at(node.type_).at(group);
    const auto  found   = records.find(name);
    if (found == records.end()) {
        throw std::invalid_argument(
            node.type_ + " has no " + group + " entry " + std::string{name});
    }
    return *found;
}

/**
 * @brief Check typed values before passing them to the integrator or serializing a graph.
 * @param type Socket or property type.
 * @param value Proposed node value.
 * @return True for a finite value of the requested type.
 */
bool Matches(std::string_view type, const ShaderValue& value) {
    if (const auto* scalar = std::get_if<float>(&value)) {
        return type == "float" && std::isfinite(*scalar);
    }
    if (const auto* color = std::get_if<Color>(&value)) {
        return type == "color" && std::isfinite(color->r_) && std::isfinite(color->g_) &&
               std::isfinite(color->b_) && std::isfinite(color->a_);
    }
    if (const auto* vector = std::get_if<glm::vec3>(&value)) {
        return type == "vec3" && std::isfinite(vector->x) && std::isfinite(vector->y) &&
               std::isfinite(vector->z);
    }
    return (type == "INT" && std::holds_alternative<int>(value)) ||
           (type == "bool" && std::holds_alternative<bool>(value)) ||
           (type == "STRING" && std::holds_alternative<std::string>(value));
}

/**
 * @brief Read a validated enum without allocating a temporary string.
 * @param node Source node in the editable pool or a frozen program.
 * @param key Property name.
 * @param fallback Default selection for an unset property.
 * @return Stored selection or the caller's fallback.
 */
std::string_view Choice(const ShaderNode& node, std::string_view key, std::string_view fallback) {
    const auto found = node.properties_.find(key);
    return found == node.properties_.end() ? fallback : std::get<std::string>(found->second);
}

/**
 * @brief Exclude inactive arithmetic and texture branches from execution without deleting authored
 * links.
 * @param node Consumer whose current mode controls socket availability.
 * @param socket Input on that consumer.
 * @return Whether the socket participates in evaluation.
 */
bool ActiveInput(const ShaderNode& node, std::string_view socket) {
    if (node.type_ == "metallic") {
        /*
         * Keep both sets of wires in the pool. A mode edit selects the live
         * subgraph at publication, even when a disabled input is a texture.
         */
        const bool physical = Choice(node, "fresnelType", "F82") == "PHYSICAL_CONDUCTOR";
        if (socket == "baseColor" || socket == "edgeTint") {
            return !physical;
        }
        if (socket == "ior" || socket == "extinction") {
            return physical;
        }
    }
    if (node.type_ == "math") {
        const auto arity = Detail::MathArity(Detail::MathOpcode(Choice(node, "operation", "ADD")));
        return socket == "value" || (socket == "b" && arity >= 2) || (socket == "c" && arity == 3);
    }
    if (node.type_ == "mix" && socket != "factor") {
        const auto type = Choice(node, "dataType", "FLOAT");
        return type == "RGBA"     ? socket == "colorA" || socket == "colorB"
               : type == "VECTOR" ? socket == "vectorA" || socket == "vectorB"
                                  : socket == "a" || socket == "b";
    }
    if (node.type_ == "vectorMath") {
        const auto op = Choice(node, "operation", "ADD");
        if (socket == "scale") {
            return op == "SCALE" || op == "REFRACT";
        }
        if (socket == "vectorC") {
            return op == "MULTIPLY_ADD" || op == "WRAP" || op == "FACEFORWARD";
        }
        if (socket == "vectorB") {
            return op != "LENGTH" && op != "NORMALIZE" && op != "SCALE" && op != "ABSOLUTE" &&
                   op != "SIGN" && op != "ROUND" && op != "FLOOR" && op != "CEIL" &&
                   op != "FRACTION" && op != "SINE" && op != "COSINE" && op != "TANGENT";
        }
    }
    if (node.type_ != "voronoi" && node.type_ != "whiteNoise" && node.type_ != "noise") {
        return true;
    }

    /*
     * In one dimension W replaces the spatial input. Only four dimensions
     * use both. Inactive links still participate in cycle detection.
     */
    const auto dims = Choice(node, "dimensions", "3D");
    if (socket == "vector") {
        return dims != "1D";
    }
    if (socket == "w") {
        return dims == "1D" || dims == "4D";
    }
    if (node.type_ == "noise") {
        const auto mode = Choice(node, "fractal", "FBM");
        if (socket == "offset") {
            return mode != "FBM" && mode != "MULTIFRACTAL";
        }
        return socket != "gain" || mode == "HYBRID_MULTIFRACTAL" || mode == "RIDGED_MULTIFRACTAL";
    }
    const auto feature = Choice(node, "feature", "F1");
    if (socket == "smoothness") {
        return feature == "SMOOTH_F1";
    }
    if (socket == "exponent") {
        return dims != "1D" && feature != "DISTANCE_TO_EDGE" && feature != "N_SPHERE_RADIUS" &&
               Choice(node, "metric", "EUCLIDEAN") == "MINKOWSKI";
    }
    return feature != "N_SPHERE_RADIUS" ||
           (socket != "roughness" && socket != "detail" && socket != "lacunarity");
}

/**
 * @brief Reject outputs disabled by the operator selection.
 * @param node Node with the current property values.
 * @param socket Previously validated output identifier.
 * @throws std::invalid_argument If the selected operation does not produce this output.
 */
void RequireOutput(const ShaderNode& node, std::string_view socket) {
    std::string_view expected = socket;
    if (node.type_ == "vectorMath") {
        const auto             op   = node.properties_.find("operation");
        const std::string_view name = op == node.properties_.end()
                                          ? std::string_view{"ADD"}
                                          : std::string_view{std::get<std::string>(op->second)};
        const bool scalar = name == "LENGTH" || name == "DISTANCE" || name == "DOT_PRODUCT";
        expected          = scalar ? "value" : "vector";
    } else if (node.type_ == "voronoi") {
        /*
         * An edited feature can disable a previously linked socket. Validate
         * again while freezing, before any texture or draw state is published.
         */
        const auto feature    = Choice(node, "feature", "F1");
        const auto dimensions = Choice(node, "dimensions", "3D");
        if (feature == "N_SPHERE_RADIUS") {
            expected = "radius";
        } else if (
            feature == "DISTANCE_TO_EDGE" || socket == "radius" ||
            (socket == "position" && dimensions == "1D") ||
            (socket == "w" && dimensions != "1D" && dimensions != "4D")) {
            expected = "value";
        }
    } else if (node.type_ == "mix") {
        const auto             type = node.properties_.find("dataType");
        const std::string_view name = type == node.properties_.end()
                                          ? std::string_view{"FLOAT"}
                                          : std::string_view{std::get<std::string>(type->second)};
        expected = name == "FLOAT" ? "value" : name == "VECTOR" ? "vector" : "color";
    }
    if (socket != expected) {
        throw std::invalid_argument(node.type_ + " has no active output " + std::string{socket});
    }
}

/**
 * @brief Compare typed overrides without losing the sign of zero in procedural inputs.
 * @param oldValue Existing input or property.
 * @param next Proposed replacement.
 * @return True when replacing the stored value cannot change any computed sample.
 */
bool SameValue(const ShaderValue& oldValue, const ShaderValue& next) {
    const auto same = [](float x, float y) {
        return std::bit_cast<std::uint32_t>(x) == std::bit_cast<std::uint32_t>(y);
    };
    return std::visit(
        [&](const auto& old) {
            using T           = std::decay_t<decltype(old)>;
            const auto* value = std::get_if<T>(&next);
            if (!value) {
                return false;
            }
            if constexpr (std::is_same_v<T, Color>) {
                return same(old.r_, value->r_) && same(old.g_, value->g_) &&
                       same(old.b_, value->b_) && same(old.a_, value->a_);
            } else if constexpr (std::is_same_v<T, glm::vec3>) {
                return same(old.x, value->x) && same(old.y, value->y) && same(old.z, value->z);
            } else if constexpr (std::is_same_v<T, float>) {
                return same(old, *value);
            } else {
                return old == *value;
            }
        },
        oldValue);
}

/**
 * @brief Replace a socket override only after checking its declared default type.
 * @param node Node being edited.
 * @param output True for an output socket.
 * @param name Socket identifier.
 * @param value Proposed default.
 * @param type Expected domain from the active socket interface.
 * @return True when a different input was published.
 * @throws std::invalid_argument For missing or incompatible socket types.
 */
bool SetSocket(
    ShaderNode&        node,
    bool               output,
    std::string_view   name,
    const ShaderValue& value,
    std::string_view   type) {
    if (!Matches(type, value)) {
        throw std::invalid_argument("Invalid value for " + node.type_ + "." + std::string{name});
    }
    auto& overrides = output ? node.outputs_ : node.inputs_;
    if (const auto current = overrides.find(name);
        current != overrides.end() && SameValue(current->second, value)) {
        return false;
    }
    overrides.insert_or_assign(std::string{name}, value);
    return true;
}

}

/**
 * @brief Keep the output in the same pool as its upstream material nodes.
 * @param pool Optional pool shared by serial graph editors.
 */
ShaderGraph::ShaderGraph(std::shared_ptr<ShaderNodePool> pool)
    : pool_(pool ? std::move(pool) : std::make_shared<ShaderNodePool>()), nodes_(&pool_->storage_) {
    output_ = Add("output");
}

/**
 * @brief Release the private world cache before disposing of this graph's pool entries.
 */
ShaderGraph::~ShaderGraph() = default;

/**
 * @brief Expose the embedded socket declarations without file access.
 * @return Immutable catalog with socket types and supported property values.
 */
std::string_view ShaderGraph::Catalog() noexcept {
    static constexpr char kCatalog[] =
#include <node-catalog.inc>
        ;
    return {kCatalog, sizeof(kCatalog) - 1};
}

/**
 * @brief Resolve a built-in operator before allocating its editable state.
 * @param kind Operator selected by the caller.
 * @return A graph-local handle.
 * @throws std::invalid_argument For an invalid operator or a second root.
 */
ShaderNodeId ShaderGraph::Add(NodeKind kind) {
    static constexpr std::array kNames{"output",          "principled",   "diffuse",
                                       "glass",           "glossy",       "transparent",
                                       "emission",        "mixSurface",   "addSurface",
                                       "color",           "number",       "math",
                                       "vectorMath",      "clamp",        "mixColor",
                                       "combine",         "separate",     "coordinates",
                                       "mapping",         "image",        "normalMap",
                                       "checker",         "noise",        "whiteNoise",
                                       "voronoi",         "wave",         "gradient",
                                       "colorRamp",       "mapRange",     "invert",
                                       "gamma",           "luminance",    "brightnessContrast",
                                       "hueSaturation",   "combineColor", "separateColor",
                                       "vectorRotate",    "bump",         "uvMap",
                                       "brick",           "magic",        "normal",
                                       "squeeze",         "mix",          "floatCurve",
                                       "colorCurve",      "vectorCurve",  "fresnel",
                                       "layerWeight",     "blackbody",    "wavelength",
                                       "gabor",           "radialTiling", "environmentTexture",
                                       "background",      "iesTexture",   "lightFalloff",
                                       "lightPath",       "translucent",  "metallic",
                                       "cameraData",      "group",        "refraction",
                                       "geometry",        "vertexColor",  "objectInfo",
                                       "vectorTransform", "displacement", "vectorDisplacement",
                                       "tangent",         "attribute",    "outputWorld",
                                       "wireframe",       "toon"};
    const auto                  index = static_cast<std::size_t>(kind);
    if (index >= kNames.size()) {
        throw std::invalid_argument("Unknown shader operation");
    }
    return Add(kNames[index]);
}

/**
 * @brief Apply a complete declaration without exposing a partially built node.
 * @param kind Built-in operator.
 * @param bindings Arguments to validate and bind.
 * @return Handle of the completed node.
 * @throws std::logic_error For an invalid argument or source handle.
 */
ShaderNodeId ShaderGraph::Add(NodeKind kind, std::initializer_list<ShaderBinding> bindings) {
    const auto id = Add(kind);
    try {
        const auto& node = Get(id);
        for (const auto& [name, binding] : bindings) {
            if (node.inputs_.contains(name) || node.links_.contains(name) ||
                node.properties_.contains(name) || node.outputs_.contains(name)) {
                throw std::invalid_argument("Duplicate shader argument " + std::string{name});
            }
            if (const auto* link = std::get_if<ShaderLink>(&binding)) {
                Connect(link->first, link->second, id, name);
            } else if (kind == NodeKind::NUMBER || kind == NodeKind::COLOR) {
                SetOutput(id, name, std::get<ShaderValue>(binding));
            } else {
                Set(id, name, std::get<ShaderValue>(binding));
            }
        }
    } catch (...) {
        Remove(id);
        throw;
    }
    return id;
}

/**
 * @brief Reserve a process-unique handle so recycled pool addresses cannot alias old handles.
 * @param type Registered node type.
 * @return A new handle valid only in this graph.
 * @throws std::invalid_argument For an unknown type or a second material output.
 */
ShaderNodeId ShaderGraph::Add(std::string_view type) {
    if (!Schema().contains(type) || (output_ && type == "output")) {
        throw std::invalid_argument("Invalid material node " + std::string{type});
    }

    return Allocate(type);
}

/**
 * @brief Issue identities independent of addresses, editors and worker threads.
 * @return New handle shared by the ordinary and grouped allocation paths.
 */
ShaderNodeId ShaderGraph::NextId() noexcept {
    static std::atomic<ShaderNodeId> next{1};
    return next.fetch_add(1, std::memory_order_relaxed);
}

/**
 * @brief Allocate a catalog entry or an internal parameter placeholder.
 * @param type Validated operator name.
 * @return New graph-local handle.
 */
ShaderNodeId ShaderGraph::Allocate(std::string_view type) {
    const auto id = NextId();
    ShaderNode node;
    node.type_     = type;
    node.id_       = id;
    node.revision_ = ++revision_;
    nodes_.emplace(id, std::move(node));
    return id;
}

/**
 * @brief Look up socket types in the catalog or a reusable definition.
 * @param node Local source or consumer.
 * @param output Whether to resolve an output.
 * @param name Identifier on that side of the node.
 * @return Socket type valid for the lifetime of the catalog.
 * @throws std::invalid_argument For an unbound group or unknown socket.
 */
std::string_view ShaderGraph::SocketType(const ShaderNode& node, bool output, std::string_view name)
    const {
    if (node.type_ == "group") {
        const auto& child = Definition(node.id_);
        if (output) {
            const auto& link = child.Export(name);
            return child.SocketType(child.Get(link.first), true, link.second);
        }
        if (child.groups_) {
            const auto it = child.groups_->inputs_.find(name);
            if (it != child.groups_->inputs_.end()) {
                const auto& link = it->second;
                return child.SocketType(child.Get(link.first), true, link.second);
            }
        }
        throw std::invalid_argument("Unknown group input " + std::string{name});
    }
    if (node.type_ == "groupInput") {
        if (output && name == "surface" && node.outputs_.empty()) {
            return "surface";
        }
        if (output && node.outputs_.contains(name)) {
            return name == "value" ? "float" : name == "vector" ? "vec3" : "color";
        }
        throw std::invalid_argument("Unknown group parameter socket");
    }
    return Lookup(node, output ? "outputs" : "inputs", name).get_ref<const std::string&>();
}

/**
 * @brief Borrow a live node from this graph.
 * @param node Handle returned by Add or Output.
 * @return Reference valid until removal.
 * @throws std::out_of_range For foreign or removed handles.
 */
const ShaderNode& ShaderGraph::Get(ShaderNodeId node) const {
    return nodes_.at(node);
}

/**
 * @brief Select another socket on an expression without creating a node.
 * @param expression Any output of a live node in this graph.
 * @param socket Name of the desired output, such as color or position.
 * @return A link to the same producer with the selected output.
 * @throws std::invalid_argument For an unknown or disabled socket.
 * @throws std::out_of_range For a foreign or removed producer.
 */
ShaderLink ShaderGraph::Output(const ShaderLink& expression, std::string_view socket) const {
    const auto& node = Get(expression.first);
    (void)SocketType(node, true, socket);
    RequireOutput(node, socket);
    return {expression.first, std::string{socket}};
}

/**
 * @brief Invalidate the surface only for an edit that reaches its published output.
 * @param node Edited pool entry.
 * @param input Edited input, or empty for changes affecting all outputs.
 */
void ShaderGraph::InvalidateSurface(const ShaderNode& node, std::string_view input) {
    /*
     * Reconnecting a dormant producer later invalidates its live consumer.
     * Mode changes always invalidate a live node, even when they hide inputs.
     */
    if (!compiled_ || node.publication_ != publication_) {
        return;
    }
    if (!input.empty()) {
        if (!ActiveInput(node, input)) {
            return;
        }
        if (node.type_ == "group" && groups_->surface_) {
            const auto& tree = *groups_->surface_;
            for (const auto& [index, nested] : tree.children_) {
                if (tree.nodes_[index].id_ == node.id_ && !nested->inputs_.contains(input)) {
                    return;
                }
            }
        }
    }
    compiled_.reset();
}

/**
 * @brief Discard all references before releasing storage for another node.
 * @param node Handle to remove.
 * @throws std::invalid_argument For the graph output.
 * @throws std::out_of_range For foreign or removed handles.
 */
void ShaderGraph::Remove(ShaderNodeId node) {
    if (node == output_) {
        throw std::invalid_argument("The material output is permanent");
    }
    const auto& removed = Get(node);
    for (const auto& input : removed.links_) {
        --nodes_.at(input.second.first).consumers_;
    }

    /*
     * A source can fan out to several sockets on one consumer and to multiple consumers.
     */
    if (removed.consumers_) {
        for (auto& entry : nodes_) {
            if (std::erase_if(entry.second.links_, [node](const auto& link) {
                    return link.second.first == node;
                })) {
                entry.second.revision_ = ++revision_;
            }
        }
    }
    if (world_ && node == world_->root_) {
        world_.reset();
    }
    if (groups_) {
        groups_->instances_.erase(node);
        groups_->epochs_.erase(node);
        const auto uses = [node](const auto& item) { return item.second.first == node; };
        std::erase_if(groups_->inputs_, uses);
        std::erase_if(groups_->outputs_, uses);
        ++revision_;
    }
    InvalidateSurface(removed);
    nodes_.erase(node);
}

/**
 * @brief Update an input or a property using the same dispatch as declarative bindings.
 * @param node Node being edited.
 * @param input Target socket or property name.
 * @param value Typed property or default when the socket has no link.
 * @throws std::invalid_argument For incompatible inputs.
 * @throws std::out_of_range For an invalid node.
 */
void ShaderGraph::Set(ShaderNodeId node, std::string_view input, const ShaderValue& value) {
    auto& target = nodes_.at(node);

    /*
     * A placeholder has no incoming sockets. Instance defaults live on the call node.
     */
    if (target.type_ == "groupInput") {
        throw std::invalid_argument("Use SetOutput to edit a group default");
    }
    if (!target.inputs_.contains(input) &&
        Schema().at(target.type_).at("properties").contains(input)) {
        SetProperty(node, input, value);
        return;
    }
    if (SetSocket(target, false, input, value, SocketType(target, false, input))) {
        target.revision_ = ++revision_;
        InvalidateSurface(target, input);
    }
}

/**
 * @brief Author the output of a constant node.
 * @param node Constant source.
 * @param output Output identifier.
 * @param value Typed constant.
 * @throws std::invalid_argument For computed or incompatible outputs.
 * @throws std::out_of_range For an invalid node.
 */
void ShaderGraph::SetOutput(ShaderNodeId node, std::string_view output, const ShaderValue& value) {
    auto& source = nodes_.at(node);
    if (source.type_ != "color" && source.type_ != "number" && source.type_ != "groupInput") {
        throw std::invalid_argument("Computed shader output cannot be assigned");
    }
    if (SetSocket(source, true, output, value, SocketType(source, true, output))) {
        source.revision_ = ++revision_;
        InvalidateSurface(source);
    }
}

/**
 * @brief Constrain property assignments to scalar or enum entries in the schema.
 * @param node Node to configure.
 * @param property Registered property name.
 * @param value Typed argument or enum identifier.
 * @throws std::invalid_argument For an unrecognized property or value.
 * @throws std::out_of_range For an invalid node.
 */
void ShaderGraph::SetProperty(
    ShaderNodeId       node,
    std::string_view   property,
    const ShaderValue& value) {
    auto& target = nodes_.at(node);
    if (target.type_ == "groupInput") {
        throw std::invalid_argument("Group inputs have no properties");
    }
    const auto& options = Lookup(target, "properties", property);
    const auto* text    = std::get_if<std::string>(&value);
    const bool  valid =
        options.is_array()
             ? text && std::find(options.begin(), options.end(), *text) != options.end()
             : Matches(options.get_ref<const std::string&>(), value);
    if (valid && text &&
        (target.type_ == "vertexColor" || target.type_ == "tangent" ||
         target.type_ == "attribute") &&
        text->find('\0') != std::string::npos) {
        throw std::invalid_argument("Mesh attribute names cannot contain a null byte");
    }
    if (valid && target.type_ == "magic" && property == "depth") {
        const auto depth = std::get<int>(value);
        if (depth < 0 || depth > 10) {
            throw std::invalid_argument("Magic depth must be between 0 and 10");
        }
    }
    if (!valid || node == output_) {
        throw std::invalid_argument("Invalid shader property " + std::string{property});
    }
    if (const auto current = target.properties_.find(property);
        current != target.properties_.end() && SameValue(current->second, value)) {
        return;
    }
    target.properties_.insert_or_assign(std::string{property}, value);
    target.revision_ = ++revision_;
    InvalidateSurface(target);
}

/**
 * @brief Share an immutable texture across node snapshots.
 * @param node Image source node.
 * @param image Texture to retain, or an empty handle.
 * @throws std::invalid_argument For nodes without image storage.
 * @throws std::out_of_range For an invalid node.
 */
void ShaderGraph::SetImage(ShaderNodeId node, std::shared_ptr<const Texture> image) {
    auto& target = nodes_.at(node);
    if (target.type_ != "image" && target.type_ != "environmentTexture") {
        throw std::invalid_argument("Expected an image node");
    }
    if (target.image_ == image) {
        return;
    }
    target.image_    = std::move(image);
    target.revision_ = ++revision_;
    InvalidateSurface(target);
}

/**
 * @brief Replace measured photometry while preserving prior material snapshots.
 * @param node Photometric texture node in this graph.
 * @param profile Immutable intensity profile or an empty binding.
 * @throws std::out_of_range If the node does not belong to this graph.
 * @throws std::invalid_argument For a different kind of node.
 */
void ShaderGraph::SetIesProfile(ShaderNodeId node, std::shared_ptr<const IesProfile> profile) {
    auto& target = nodes_.at(node);
    if (target.type_ != "iesTexture") {
        throw std::invalid_argument("Expected an IES Texture node");
    }
    if (target.ies_ != profile) {
        target.ies_      = std::move(profile);
        target.revision_ = ++revision_;
        InvalidateSurface(target);
    }
}

/**
 * @brief Declare a reusable photometric texture for an explicit vector or an incoming world ray.
 * @param profile Immutable measured distribution.
 * @param direction Optional vector socket in the photometric frame.
 * @param strength Photometric gain or a scalar signal.
 * @return Linear intensity factor.
 * @throws std::invalid_argument For incompatible connections.
 * @throws std::out_of_range For a stale or foreign producer.
 */
ShaderLink ShaderGraph::IesTexture(
    std::shared_ptr<const IesProfile> profile,
    const ShaderLink&                 direction,
    ShaderInput                       strength) {
    const ShaderBinding gain{"strength", strength.value_};
    ShaderNodeId        node;
    if (direction.first) {
        const ShaderBinding vector{"vector", direction};
        node = Add(NodeKind::IES_TEXTURE, {gain, vector});
    } else {
        node = Add(NodeKind::IES_TEXTURE, {gain});
    }
    SetIesProfile(node, std::move(profile));
    return {node, "factor"};
}

/**
 * @brief Traverse dependencies in postorder to obtain a stable execution schedule.
 * @param roots Endpoints in the requested schedule.
 * @param activeOnly Skip disabled texture inputs when compiling.
 * @return Each reachable node once, before all of its consumers.
 */
std::vector<ShaderNodeId> ShaderGraph::Dependencies(
    std::span<const ShaderNodeId> roots,
    bool                          activeOnly) const {
    /*
     * Expand each handle once. A return marker emits the consumer after all its inputs.
     * Links are already acyclic because Connect validates each replacement.
     */
    std::vector<std::pair<ShaderNodeId, bool>> pending;
    pending.reserve(roots.size());
    for (auto it = roots.rbegin(); it != roots.rend(); ++it) {
        pending.emplace_back(*it, false);
    }
    std::unordered_set<ShaderNodeId> visited;
    std::vector<ShaderNodeId>        order;
    while (!pending.empty()) {
        const auto [id, returning] = pending.back();
        pending.pop_back();
        if (returning) {
            order.push_back(id);
        } else if (visited.insert(id).second) {
            pending.emplace_back(id, true);
            const auto& node = Get(id);
            for (const auto& link : node.links_) {
                if (activeOnly && !ActiveInput(node, link.first)) {
                    continue;
                }
                pending.emplace_back(link.second.first, false);
            }
        }
    }
    return order;
}

/**
 * @brief Check producer and consumer domains after resolving the live group interface.
 * @param from Type emitted by the producer.
 * @param to Type accepted by the consumer.
 * @param consumer Operator receiving the connection.
 * @return True only for a permitted implicit numeric conversion.
 * @throws std::invalid_argument For an unsupported conversion.
 */
bool ShaderGraph::RequireConnection(
    std::string_view from,
    std::string_view to,
    std::string_view consumer) {
    /*
     * Background closures flow through shader combiners and group inputs.
     * A mesh terminal still cannot consume a Background directly.
     */
    if (from == to || (from == "world" && to == "surface" &&
                       (consumer == "mixSurface" || consumer == "addSurface" ||
                        consumer == "outputWorld" || consumer == "group"))) {
        return false;
    }

    /*
     * Numeric coordinates, colors and factors support implicit conversion. Closures,
     * rotations and strings must remain in their declared domains.
     */
    const auto numeric = [](std::string_view type) {
        return type == "float" || type == "vec3" || type == "color" || type == "INT" ||
               type == "bool";
    };
    if (!numeric(from) || !numeric(to)) {
        throw std::invalid_argument("Incompatible shader sockets");
    }
    return true;
}

/**
 * @brief Check socket compatibility and prevent a back edge before changing the graph.
 * @param source Upstream node.
 * @param output Name of the upstream socket.
 * @param destination Node receiving the connection.
 * @param input Destination socket.
 * @throws std::invalid_argument For invalid sockets, incompatible values or cycles.
 * @throws std::out_of_range For an invalid node.
 */
void ShaderGraph::Connect(
    ShaderNodeId     source,
    std::string_view output,
    ShaderNodeId     destination,
    std::string_view input) {
    auto&       consumer = nodes_.at(destination);
    const auto& from     = SocketType(Get(source), true, output);
    const auto& to       = SocketType(consumer, false, input);
    RequireOutput(Get(source), output);

    RequireConnection(from, to, consumer.type_);
    /*
     * Changing sockets on the same producer cannot introduce a cycle.
     * Preserve fan-out counts and skip a walk over the entire upstream graph.
     */
    const auto previous = consumer.links_.find(input);
    if (previous != consumer.links_.end() && previous->second.first == source) {
        if (previous->second.second != output) {
            previous->second.second.assign(output);
            consumer.revision_ = ++revision_;
            InvalidateSurface(consumer, input);
        }
        return;
    }
    /*
     * A new leaf cannot be an ancestor of the source. Only rewiring a consumed
     * node requires a search. This keeps constructing a long chain linear.
     */
    if (source == destination) {
        throw std::invalid_argument("Shader connection would create a cycle");
    }
    if (consumer.consumers_) {
        const auto upstream = Dependencies({&source, 1}, false);
        if (std::find(upstream.begin(), upstream.end(), destination) != upstream.end()) {
            throw std::invalid_argument("Shader connection would create a cycle");
        }
    }

    /*
     * Commit counts after insertion succeeds. A rejected edit leaves the cached
     * program and both the previous producer and consumer unchanged.
     */
    const auto replaced =
        previous == consumer.links_.end() ? ShaderNodeId{} : previous->second.first;
    consumer.links_.insert_or_assign(std::string{input}, ShaderLink{source, std::string{output}});
    if (replaced) {
        --nodes_.at(replaced).consumers_;
    }
    ++nodes_.at(source).consumers_;
    consumer.revision_ = ++revision_;
    InvalidateSurface(consumer, input);
}

/**
 * @brief Drop an incoming connection without changing the default value.
 * @param node Consumer.
 * @param input Socket to detach.
 * @throws std::invalid_argument For an unknown socket.
 * @throws std::out_of_range For an invalid node.
 */
void ShaderGraph::Disconnect(ShaderNodeId node, std::string_view input) {
    auto& target = nodes_.at(node);
    (void)SocketType(target, false, input);
    if (const auto link = target.links_.find(input); link != target.links_.end()) {
        --nodes_.at(link->second.first).consumers_;
        InvalidateSurface(target, input);
        target.links_.erase(link);
        target.revision_ = ++revision_;
    }
}

/**
 * @brief Compact live dependencies and freeze all authored values and texture owners.
 * @return Surface retaining the compiled graph independently of the pool.
 * @throws std::invalid_argument For a disconnected output.
 * @throws std::domain_error For unsupported operations.
 */
MeshMaterial ShaderGraph::Compile() const {
    RefreshGroups(false);
    if (compiled_) {
        return *compiled_;
    }
    const auto& links = Get(output_).links_;
    if (!links.contains("surface")) {
        throw std::invalid_argument("Connect a surface before compiling a material");
    }

    ++publication_;
    auto program = Freeze(output_);
    /*
     * A single shared program survives both MeshMaterial copies and explicit publications.
     */
    auto surface = Detail::CompileSurface(*program, bake_size_, bakes_);
    if (groups_) {
        groups_->surface_ = program->source_;
    }
    surface.shader_program_ = std::move(program);
    compiled_               = std::make_shared<MeshMaterial>(surface);
    return surface;
}

/**
 * @brief Exclude disabled sockets without modifying their editable connections.
 * @param node Entry selected for the new publication.
 * @return Active local copy before index remapping.
 */
ShaderNode ShaderGraph::Snapshot(const ShaderNode& node) {
    ShaderNode copy     = node;
    const auto disabled = [&](const auto& item) { return !ActiveInput(node, item.first); };
    std::erase_if(copy.links_, disabled);
    std::erase_if(copy.inputs_, disabled);
    return copy;
}

/**
 * @brief Freeze a material or an output expression into dense execution order.
 * @param root Terminal node of the requested graph.
 * @param socket Selected preview socket, empty for material and world outputs.
 * @return Program independent of all mutable editors.
 * @throws std::invalid_argument For invalid group or node connections.
 */
std::shared_ptr<Detail::CompiledGraph> ShaderGraph::Freeze(
    ShaderNodeId     root,
    std::string_view socket) const {
    auto program = std::make_shared<Detail::CompiledGraph>();
    if (groups_) {
        Detail::GroupBuilder{}.Build(*this, {root, std::string{socket}}, *program);
    } else {
        /*
         * Ordinary materials pay no hierarchy or instance bookkeeping costs.
         */
        const auto                                    order = Dependencies({&root, 1}, true);
        std::unordered_map<ShaderNodeId, std::size_t> offsets;
        offsets.reserve(order.size());
        program->nodes_.reserve(order.size());
        for (const auto id : order) {
            offsets.emplace(id, program->nodes_.size());
            const auto& source = Get(id);
            if (root == output_) {
                source.publication_ = publication_;
            }
            auto& copy = program->nodes_.emplace_back(Snapshot(source));
            for (auto& link : copy.links_) {
                RequireOutput(Get(link.second.first), link.second.second);
                link.second.first = offsets.at(link.second.first);
            }
        }
        program->terminal_ = {order.size() - 1, std::string{socket}};
    }

    /*
     * Resolve sampling and color requirements after substitution. A parameter
     * can change from a constant to a camera program or UV texture at any edit.
     */
    for (auto& copy : program->nodes_) {
        copy.spatial_ = Detail::ReadsCoordinates(copy);
        copy.extended_range_ =
            copy.type_ == "wavelength" || copy.type_ == "blackbody" ||
            copy.type_ == "environmentTexture" || copy.type_ == "iesTexture" ||
            copy.type_ == "lightFalloff" || copy.type_ == "lightPath" ||
            copy.type_ == "cameraData" || copy.type_ == "geometry" || copy.type_ == "vertexColor" ||
            copy.type_ == "objectInfo" || copy.type_ == "vectorTransform" ||
            copy.type_ == "displacement" || copy.type_ == "vectorDisplacement" ||
            copy.type_ == "wireframe" || copy.type_ == "tangent" || copy.type_ == "attribute" ||
            (copy.type_ == "noise" && (Choice(copy, "fractal", "FBM") != "FBM" ||
                                       (copy.properties_.contains("normalize") &&
                                        !std::get<bool>(copy.properties_.at("normalize")))));
        for (const auto& link : copy.links_) {
            if (link.second.second == "color") {
                program->nodes_[link.second.first].needs_color_ = true;
            }
            const auto& producer = program->nodes_[link.second.first];
            copy.extended_range_ |= producer.extended_range_;
            copy.spatial_ |= producer.spatial_;
            copy.filtered_ |= producer.filtered_;
            copy.revision_ = std::max(copy.revision_, producer.revision_);
        }
        /*
         * Keep forward-only operations in the frozen graph for realtime
         * shading and independent export of the authored material.
         */
        program->has_squeeze_ |= copy.type_ == "squeeze";
        copy.filtered_ |= copy.type_ == "squeeze";
        /*
         * EEVEE includes the edge at exactly the requested width.
         * Cycles tests the open interval, even for a zero width.
         */
        copy.filtered_ |= copy.type_ == "wireframe";
        /*
         * EEVEE evaluates Toon as a diffuse closure. Keep the cone parameters
         * exclusively in the path variant, including when used by a group.
         */
        copy.filtered_ |= copy.type_ == "toon";

        /*
         * Forward normals use the direction transform with normalization.
         * Path normals use the inverse transpose and preserve identity inputs.
         * Displacement inherits both differences even for a world-space normal.
         */
        copy.filtered_ |=
            copy.type_ == "displacement" || copy.type_ == "tangent" ||
            (copy.type_ == "vectorDisplacement" && Choice(copy, "space", "TANGENT") == "TANGENT") ||
            (copy.type_ == "vectorTransform" && Choice(copy, "vectorType", "VECTOR") == "NORMAL");
        /*
         * A named mesh stream can resolve to a UV on a later draw. Its
         * scalar conversion differs between engines. Uniform properties
         * always use the same conversion and share one compiled surface.
         */
        copy.filtered_ |=
            copy.type_ == "attribute" && Choice(copy, "attributeType", "GEOMETRY") == "GEOMETRY";
        copy.filtered_ |= copy.type_ == "lightFalloff" || copy.type_ == "wavelength" ||
                          copy.type_ == "environmentTexture" ||
                          (copy.type_ == "blackbody" && copy.spatial_);
    }

    if (program->terminal_.second == "color") {
        program->nodes_.at(program->terminal_.first).needs_color_ = true;
    }
    return program;
}

/**
 * @brief Set piecewise linear control points for a shader curve, extending the endpoint slopes.
 * @param node Scalar, color or vector curve.
 * @param channel Scalar uses 0, RGB and XYZ use 0 to 2, and combined RGB uses 3.
 * @param points Ordered finite XY pairs copied before return. An empty span restores identity.
 * @throws std::invalid_argument For an incompatible channel or invalid control points.
 * @throws std::out_of_range For a stale handle.
 */
void ShaderGraph::SetCurve(ShaderNodeId node, unsigned channel, std::span<const glm::vec2> points) {
    auto&      target = nodes_.at(node);
    const auto count  = target.type_ == "floatCurve"    ? 1u
                        : target.type_ == "vectorCurve" ? 3u
                        : target.type_ == "colorCurve"  ? 4u
                                                        : 0u;
    if (channel >= count || points.size() == 1) {
        throw std::invalid_argument("Invalid curve channel or point count");
    }
    float last = -std::numeric_limits<float>::infinity();
    for (const auto& point : points) {
        if (!std::isfinite(point.x) || !std::isfinite(point.y) || point.x <= last) {
            throw std::invalid_argument(
                "Curve points require finite values and increasing positions");
        }
        last = point.x;
    }
    /*
     * Publish only after allocation succeeds. Prior compiled materials retain their
     * control points independently of later edits or destruction of the editor.
     */
    if (!target.curves_ && points.empty()) {
        return;
    }
    auto curves = target.curves_ ? std::make_shared<ShaderNode::Curves>(*target.curves_)
                                 : std::make_shared<ShaderNode::Curves>();
    (*curves)[channel].assign(points.begin(), points.end());
    target.curves_   = std::move(curves);
    target.revision_ = ++revision_;
    InvalidateSurface(target);
}

/**
 * @brief Validate the complete stop list before replacing the previous ramp.
 * @param node Color ramp identity.
 * @param stops Ordered positions and colors.
 * @throws std::invalid_argument For invalid stops or a different operator.
 * @throws std::out_of_range For an invalid handle.
 */
void ShaderGraph::SetRamp(ShaderNodeId node, std::span<const RampStop> stops) {
    auto& ramp = nodes_.at(node);
    if (ramp.type_ != "colorRamp" || stops.size() < 2) {
        throw std::invalid_argument("Expected a ramp with at least two colors");
    }
    float previous = -1;
    for (const auto& stop : stops) {
        if (!(stop.position_ > previous && stop.position_ >= 0 && stop.position_ <= 1) ||
            !Matches("color", stop.color_)) {
            throw std::invalid_argument("Invalid ramp stop");
        }
        previous = stop.position_;
    }
    ramp.ramp_     = std::make_shared<const std::vector<RampStop>>(stops.begin(), stops.end());
    ramp.revision_ = ++revision_;
    InvalidateSurface(ramp);
}

/**
 * @brief Change the resolution for the next material publication.
 * @param size Dimensions in texels.
 * @throws std::invalid_argument If either extent is outside the supported range.
 */
void ShaderGraph::SetBakeSize(PixelSize size) {
    if (size.width_ < 1 || size.height_ < 1 || size.width_ > 4096 || size.height_ > 4096) {
        throw std::invalid_argument("Invalid material texture size");
    }
    if (size != bake_size_) {
        bake_size_ = size;
        compiled_.reset();
    }
}

/**
 * @brief Preview an arbitrary reachable numeric socket without editing the graph.
 * @param node Source handle.
 * @param output Socket on the selected node.
 * @param size Dimensions of the returned texture.
 * @return Independent texture of the evaluated expression.
 * @throws std::logic_error For stale handles, invalid sockets or unsupported values.
 */
std::shared_ptr<const Texture>
ShaderGraph::Bake(ShaderNodeId node, std::string_view output, PixelSize size) const {
    const auto& source = Get(node);
    const auto  type   = SocketType(source, true, output);
    if (type == "world" || type == "surface" ||
        (output == "normal" && source.type_ != "normal" && source.type_ != "group")) {
        throw std::invalid_argument("Bake expects a numeric socket");
    }
    RequireOutput(source, output);
    const auto program = Freeze(node, output);
    ShaderNode sink;
    sink.links_.emplace("color", program->terminal_);
    return Detail::Bake(*program, sink, size).texture_;
}

}
