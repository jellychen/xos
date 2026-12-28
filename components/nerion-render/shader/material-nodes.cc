/**
 * @file material-nodes.cc
 * @brief Build common node connections through the graph's validated authoring path.
 */

#include "shader-graph.h"

#include <cmath>
#include <numbers>
#include <stdexcept>

namespace XOS::Nerion {

/**
 * @brief Apply a scalar Math operation to one, two or three literals or node outputs.
 * @param operation Catalog operation name, for example MULTIPLY.
 * @param a First scalar input.
 * @param b Second input, ignored by unary operations.
 * @param c Third input for multiply-add, compare, smooth extrema and wrap.
 * @return Reusable value socket in this graph.
 * @throws std::invalid_argument For an unsupported operation or input type.
 * @throws std::out_of_range For foreign or removed nodes.
 */
ShaderLink
ShaderGraph::Math(std::string_view operation, ShaderInput a, ShaderInput b, ShaderInput c) {
    const auto node =
        Add(NodeKind::MATH,
            {
                {"operation", std::string{operation}},
                {    "value",               a.value_},
                {        "b",               b.value_},
                {        "c",               c.value_}
    });
    return {node, "value"};
}

/**
 * @brief Create a single pool entry for all object attributes.
 * @return Typed output links independent of the current scene.
 */
ObjectInfoOutputs ShaderGraph::ObjectInfo() {
    const auto node = Add(NodeKind::OBJECT_INFO);
    return {
        {node,      "location"},
        {node,         "color"},
        {node,         "alpha"},
        {node,   "objectIndex"},
        {node, "materialIndex"},
        {node,        "random"}
    };
}

/**
 * @brief Declare two links to one mesh color attribute.
 * @param layerName Borrowed name to copy, or empty to select the active stream.
 * @return Linear RGB and alpha links valid in this pool.
 * @throws std::invalid_argument For a layer name containing a null byte.
 */
VertexColorOutputs ShaderGraph::VertexColor(std::string_view layerName) {
    const auto node =
        Add(NodeKind::VERTEX_COLOR,
            {
                {"layerName", std::string{layerName}}
    });
    return {
        {node, "color"},
        {node, "alpha"}
    };
}

/**
 * @brief Declare geometry outputs that share one live shading point.
 * @return Socket links owned by the current graph.
 */
GeometryOutputs ShaderGraph::Geometry() {
    const auto node = Add(NodeKind::GEOMETRY);
    return {
        {node,        "position"},
        {node,          "normal"},
        {node,      "trueNormal"},
        {node,        "incoming"},
        {node,      "backfacing"},
        {node,      "parametric"},
        {node,         "tangent"},
        {node,      "pointiness"},
        {node, "randomPerIsland"}
    };
}

/**
 * @brief Declare one reusable edge measurement in the pool.
 * @param size Full width or a live scalar input.
 * @param usePixelSize Whether the footprint follows the active camera.
 * @return Edge mask on the factor socket.
 * @throws std::invalid_argument For an invalid input.
 * @throws std::out_of_range For a stale producer.
 */
ShaderLink ShaderGraph::Wireframe(ShaderInput size, bool usePixelSize) {
    const auto node =
        Add(NodeKind::WIREFRAME,
            {
                {        "size",  size.value_},
                {"usePixelSize", usePixelSize}
    });
    return {node, "factor"};
}

/**
 * @brief Bind radius, sample count and optional normal in a single node transaction.
 * @param radius World-space search extent or scalar socket.
 * @param samples Probe count in the inclusive range 2 to 128.
 * @param normal Optional world-space direction. An omitted socket uses the shading frame.
 * @return The new node's signed normal output.
 * @throws std::invalid_argument If the sample count or socket value is invalid.
 * @throws std::out_of_range If a connection references a stale node.
 */
ShaderLink
ShaderGraph::Bevel(ShaderInput radius, unsigned samples, std::optional<ShaderInput> normal) {
    if (samples < 2 || samples > 128) {
        throw std::invalid_argument("Bevel requires 2 to 128 samples");
    }
    const ShaderBinding extent{"radius", radius.value_};
    const ShaderBinding count{"samples", int(samples)};
    const auto          node = normal ? Add(NodeKind::BEVEL,
                                            {
                                       extent, count, {"normal", normal->Vector()}
    })
                                      : Add(NodeKind::BEVEL, {extent, count});
    return {node, "normal"};
}

/**
 * @brief Declare one ray query and retain the optional normal socket's connection state.
 * @param distance World-space query radius or scalar link.
 * @param color Scene-linear modulation or link.
 * @param normal Optional direction in world space.
 * @param samples Directions per hit in the inclusive range 1 to 128.
 * @param inside Reverse the query direction.
 * @param onlyLocal Restrict occluders to this object instance.
 * @return A pair of sockets into the same pooled node.
 * @throws std::invalid_argument For invalid samples or incompatible declarations.
 * @throws std::out_of_range For a stale producer handle.
 */
AmbientOcclusionOutputs ShaderGraph::AmbientOcclusion(
    ShaderInput                distance,
    ShaderInput                color,
    std::optional<ShaderInput> normal,
    unsigned                   samples,
    bool                       inside,
    bool                       onlyLocal) {
    if (samples < 1 || samples > 128) {
        throw std::invalid_argument("Ambient occlusion requires 1 to 128 samples");
    }
    /*
     * Bind all inputs in one transaction so a stale link cannot leave a
     * partially configured node in the pool.
     */
    const auto node = normal ? Add(NodeKind::AMBIENT_OCCLUSION,
                                   {
                                       { "distance",  distance.value_},
                                       {    "color",     color.Tint()},
                                       {   "normal", normal->Vector()},
                                       {  "samples",     int(samples)},
                                       {   "inside",           inside},
                                       {"onlyLocal",        onlyLocal}
    })
                             : Add(NodeKind::AMBIENT_OCCLUSION,
                                   {{"distance", distance.value_},
                                    {"color", color.Tint()},
                                    {"samples", int(samples)},
                                    {"inside", inside},
                                    {"onlyLocal", onlyLocal}});
    return {
        {node, "color"},
        {node,    "ao"}
    };
}

/**
 * @brief Declare one named input with independent color and alpha.
 * @param name Requested property or mesh stream.
 * @param source Attribute domain.
 * @return Links sharing the same source node.
 * @throws std::invalid_argument For an invalid source or embedded null.
 */
AttributeOutputs ShaderGraph::Attribute(std::string_view name, std::string_view source) {
    const auto node =
        Add(NodeKind::ATTRIBUTE,
            {
                {"attributeName",   std::string{name}},
                {"attributeType", std::string{source}}
    });
    return {
        {node,  "color"},
        {node, "vector"},
        {node, "factor"},
        {node,  "alpha"}
    };
}

/**
 * @brief Declare the generated-coordinate variant of the tangent node.
 * @param axis Local axis X, Y or Z.
 * @return Link to the new direction.
 * @throws std::invalid_argument For an unknown axis.
 */
ShaderLink ShaderGraph::Tangent(std::string_view axis) {
    const auto node =
        Add(NodeKind::TANGENT,
            {
                {"directionType",          "RADIAL"},
                {         "axis", std::string{axis}}
    });
    return {node, "tangent"};
}

/**
 * @brief Declare a UV tangent and copy the requested stream name.
 * @param uvMap Optional name of the primary UV layer.
 * @return Link to the new direction.
 * @throws std::invalid_argument For a name containing a null byte.
 */
ShaderLink ShaderGraph::UvTangent(std::string_view uvMap) {
    const auto node =
        Add(NodeKind::TANGENT,
            {
                {"directionType",           "UV_MAP"},
                {        "uvMap", std::string{uvMap}}
    });
    return {node, "tangent"};
}

/**
 * @brief Bind the three camera outputs to one node, independent of the active scene.
 * @return View vector, depth along the optical axis and Euclidean distance.
 */
std::array<ShaderLink, 3> ShaderGraph::CameraData() {
    const auto node = Add(NodeKind::CAMERA_DATA);
    return {
        ShaderLink{node,       "vector"},
        ShaderLink{node,   "viewZDepth"},
        ShaderLink{node, "viewDistance"}
    };
}

/**
 * @brief Allocate a single source for all Light Path socket reads.
 * @return The camera flag on the new graph-local node.
 */
ShaderLink ShaderGraph::LightPath() {
    return {Add(NodeKind::LIGHT_PATH), "isCameraRay"};
}

/**
 * @brief Control the distance response of an emitter.
 * @param strength Incident power before distance compensation. Defaults to 100.
 * @param smooth Positive squared distance at which smoothing halves the power.
 * @return Quadratic output. Select linear or constant with Output on the same link.
 * @throws std::invalid_argument For an invalid socket value.
 * @throws std::out_of_range For a removed or foreign node.
 */
ShaderLink ShaderGraph::LightFalloff(ShaderInput strength, ShaderInput smooth) {
    const auto node =
        Add(NodeKind::LIGHT_FALLOFF,
            {
                {"strength", strength.value_},
                {  "smooth",   smooth.value_}
    });
    return {node, "quadratic"};
}

/**
 * @brief Combine three scalar expressions into a reusable color.
 * @param red Linear red component.
 * @param green Linear green component.
 * @param blue Linear blue component.
 * @return Color output of the new node.
 * @throws std::invalid_argument For unsupported operations or input types.
 * @throws std::out_of_range For foreign or removed nodes.
 */
ShaderLink ShaderGraph::Rgb(ShaderInput red, ShaderInput green, ShaderInput blue) {
    return {
        Add(NodeKind::COMBINE_COLOR,
            {{"red", red.value_}, {"green", green.value_}, {"blue", blue.value_}}
            ),
        "color"
    };
}

/**
 * @brief Combine three scalar expressions into a vector.
 * @param x First component.
 * @param y Second component.
 * @param z Third component.
 * @return Vector output of the new node.
 * @throws std::invalid_argument For unsupported operations or input types.
 * @throws std::out_of_range For foreign or removed nodes.
 */
ShaderLink ShaderGraph::Xyz(ShaderInput x, ShaderInput y, ShaderInput z) {
    return {
        Add(NodeKind::COMBINE, {{"x", x.value_}, {"y", y.value_}, {"z", z.value_}}
         ), "vector"
    };
}

/**
 * @brief Read individual components from one shared color producer.
 * @param color Linear RGB value or output.
 * @return Red, green and blue outputs in order.
 * @throws std::invalid_argument For unsupported operations or input types.
 * @throws std::out_of_range For foreign or removed nodes.
 */
std::array<ShaderLink, 3> ShaderGraph::SplitRgb(ShaderInput color) {
    const auto node =
        Add(NodeKind::SEPARATE_COLOR,
            {
                {"color", color.Tint()}
    });
    return {
        ShaderLink{node,   "red"},
        ShaderLink{node, "green"},
        ShaderLink{node,  "blue"}
    };
}

/**
 * @brief Read individual components from one shared vector producer.
 * @param vector Three component value or output.
 * @return X, Y and Z outputs in order.
 * @throws std::invalid_argument For unsupported operations or input types.
 * @throws std::out_of_range For foreign or removed nodes.
 */
std::array<ShaderLink, 3> ShaderGraph::SplitXyz(ShaderInput vector) {
    const auto node =
        Add(NodeKind::SEPARATE,
            {
                {"vector", vector.Vector()}
    });
    return {
        ShaderLink{node, "x"},
        ShaderLink{node, "y"},
        ShaderLink{node, "z"}
    };
}

/**
 * @brief Apply one Vector Math operation and select its active output.
 * @param operation Catalog operation such as NORMALIZE or DOT_PRODUCT.
 * @param a First vector input.
 * @param b Second vector, or the multiplier for SCALE. Defaults to zero.
 * @param c Third vector, or the ratio for REFRACT. Defaults to zero.
 * @return The scalar output of a reduction or the resulting vector.
 * @throws std::invalid_argument For unsupported operations or input types.
 * @throws std::out_of_range For foreign or removed nodes.
 */
ShaderLink
ShaderGraph::VectorMath(std::string_view operation, ShaderInput a, ShaderInput b, ShaderInput c) {
    const bool scale   = operation == "SCALE";
    const bool refract = operation == "REFRACT";
    const auto node =
        Add(NodeKind::VECTOR_MATH,
            {
                {                  "operation",          std::string{operation}},
                {                     "vector",                      a.Vector()},
                {  scale ? "scale" : "vectorB",   scale ? b.value_ : b.Vector()},
                {refract ? "scale" : "vectorC", refract ? c.value_ : c.Vector()}
    });
    const bool scalar =
        operation == "DOT_PRODUCT" || operation == "DISTANCE" || operation == "LENGTH";
    return {node, scalar ? "value" : "vector"};
}

/**
 * @brief Declare one space conversion without capturing a scene transform.
 * @param vector Input literal or linked vector.
 * @param from Source coordinate system.
 * @param to Destination coordinate system.
 * @param type Treatment of translation, scale and normalization.
 * @return Reusable vector socket.
 * @throws std::invalid_argument For an unsupported conversion or input type.
 * @throws std::out_of_range For a removed or foreign input.
 */
ShaderLink ShaderGraph::VectorTransform(
    ShaderInput      vector,
    std::string_view from,
    std::string_view to,
    std::string_view type) {
    const auto node =
        Add(NodeKind::VECTOR_TRANSFORM,
            {
                {     "vector",   vector.Vector()},
                {"convertFrom", std::string{from}},
                {  "convertTo",   std::string{to}},
                { "vectorType", std::string{type}}
    });
    return {node, "vector"};
}

/**
 * @brief Declare a height offset with an optional normal source in this graph.
 * @param height Sampled or constant height.
 * @param midlevel Neutral sample.
 * @param scale Offset per unit of height.
 * @param space Coordinate system in which the offset is measured.
 * @param normal Optional normal socket. An empty link uses the shading normal.
 * @return Signed displacement vector in world coordinates.
 * @throws std::invalid_argument For an invalid space or socket value.
 * @throws std::out_of_range For a removed or foreign producer.
 */
ShaderLink ShaderGraph::Displacement(
    ShaderInput       height,
    ShaderInput       midlevel,
    ShaderInput       scale,
    std::string_view  space,
    const ShaderLink& normal) {
    /*
     * Keep the hidden normal socket absent until explicitly connected.
     * A connected zero vector must remain distinct from the default.
     */
    const auto node =
        Add(NodeKind::DISPLACEMENT,
            {
                {  "height",      height.value_},
                {"midlevel",    midlevel.value_},
                {   "scale",       scale.value_},
                {   "space", std::string{space}}
    });
    return {AttachNormal(node, normal), "displacement"};
}

/**
 * @brief Declare a vector offset in the selected coordinate system.
 * @param vector RGB sample or upstream output.
 * @param midlevel Shared neutral value.
 * @param scale Distance per unit of signed input.
 * @param space Tangent, object or world coordinate system.
 * @return Reusable world-space displacement output.
 * @throws std::invalid_argument For an invalid space or socket.
 * @throws std::out_of_range For a removed or foreign producer.
 */
ShaderLink ShaderGraph::VectorDisplacement(
    ShaderInput      vector,
    ShaderInput      midlevel,
    ShaderInput      scale,
    std::string_view space) {
    const auto node =
        Add(NodeKind::VECTOR_DISPLACEMENT,
            {
                {  "vector",      vector.Tint()},
                {"midlevel",    midlevel.value_},
                {   "scale",       scale.value_},
                {   "space", std::string{space}}
    });
    return {node, "displacement"};
}

/**
 * @brief Calculate reflection at a dielectric boundary.
 * @param ior Relative index of refraction.
 * @param normal Optional world-space normal link. Defaults to the current shading normal.
 * @return Reusable factor output in this graph.
 * @throws std::invalid_argument For an invalid socket value.
 * @throws std::out_of_range For a removed or foreign node.
 */
ShaderLink ShaderGraph::Fresnel(ShaderInput ior, const ShaderLink& normal) {
    const auto node =
        Add(NodeKind::FRESNEL,
            {
                {"ior", ior.value_}
    });
    return {AttachNormal(node, normal), "factor"};
}

/**
 * @brief Weight the silhouette using the Layer Weight node.
 * @param blend Angular response control between zero and one.
 * @param normal Optional world-space normal link. Defaults to the current shading normal.
 * @return Reusable facing output in this graph.
 * @throws std::invalid_argument For an invalid socket value.
 * @throws std::out_of_range For a removed or foreign node.
 */
ShaderLink ShaderGraph::Facing(ShaderInput blend, const ShaderLink& normal) {
    const auto node =
        Add(NodeKind::LAYER_WEIGHT,
            {
                {"blend", blend.value_}
    });
    return {AttachNormal(node, normal), "facing"};
}

/**
 * @brief Read the reflection output of a Layer Weight node.
 * @param blend Angular response control between zero and one.
 * @param normal Optional world-space normal link. Defaults to the current shading normal.
 * @return Reusable fresnel output in this graph.
 * @throws std::invalid_argument For an invalid socket value.
 * @throws std::out_of_range For a removed or foreign node.
 */
ShaderLink ShaderGraph::LayerFresnel(ShaderInput blend, const ShaderLink& normal) {
    const auto node =
        Add(NodeKind::LAYER_WEIGHT,
            {
                {"blend", blend.value_}
    });
    return {AttachNormal(node, normal), "fresnel"};
}

/**
 * @brief Expose the primary mesh UVs as a reusable vector output.
 * @return Link owned by this graph until the producer is removed.
 */
ShaderLink ShaderGraph::Uv() {
    return {Add(NodeKind::UV_MAP), "uv"};
}

/**
 * @brief Read normalized rest coordinates on a mesh or the Z-up direction in a world.
 * @return A reusable vector output. Collapsed mesh axes use the midpoint.
 */
ShaderLink ShaderGraph::Generated() {
    return {Add(NodeKind::COORDINATES), "generated"};
}

/**
 * @brief Compose a local pinhole projection using ordinary UV and vector nodes.
 * @param fov Horizontal and vertical field of view in degrees.
 * @return Reusable unnormalized direction, centered on negative Z.
 * @throws std::invalid_argument For a nonfinite angle or a degenerate view.
 */
ShaderLink ShaderGraph::UvDirection(float fov) {
    if (!(fov > 0.f && fov < 180.f)) {
        throw std::invalid_argument("Expected a UV field of view between 0 and 180 degrees");
    }
    /*
     * Spread the unit square across the image plane one unit from the
     * pinhole. Directional consumers normalize this vector once at lookup.
     */
    const float extent = static_cast<float>(std::tan(fov * (std::numbers::pi / 360.0)));
    const auto  ray =
        Add(NodeKind::VECTOR_MATH,
            {
                {"operation",                         "MULTIPLY_ADD"},
                {   "vector",                                   Uv()},
                {  "vectorB", glm::vec3{2 * extent, 2 * extent, 0.f}},
                {  "vectorC",      glm::vec3{-extent, -extent, -1.f}}
    });
    return {ray, "vector"};
}

/**
 * @brief Map a normalized signal onto a range with clamped endpoints.
 * @param value Scalar constant or output, typically a texture factor.
 * @param low Output for inputs at or below zero.
 * @param high Output for inputs at or above one.
 * @return Reusable scalar output.
 * @throws std::invalid_argument For an invalid socket value.
 * @throws std::out_of_range For a removed or foreign node.
 */
ShaderLink ShaderGraph::Remap(ShaderInput value, ShaderInput low, ShaderInput high) {
    /*
     * Keep the normalized input interval and clamp behavior of Map Range.
     */
    const auto node =
        Add(NodeKind::MAP_RANGE,
            {
                {"value", value.value_},
                {"toMin",   low.value_},
                {"toMax",  high.value_}
    });
    return {node, "value"};
}

/**
 * @brief Convert a temperature signal to a scene-linear light color.
 * @param temperature Absolute temperature in kelvin, or a scalar output.
 * @return Color output which may exceed one in individual channels.
 * @throws std::invalid_argument For an invalid socket value.
 * @throws std::out_of_range For a removed or foreign node.
 */
ShaderLink ShaderGraph::Blackbody(ShaderInput temperature) {
    /*
     * Pass kelvin through unchanged so linked values can exceed one.
     */
    const auto node =
        Add(NodeKind::BLACKBODY,
            {
                {"temperature", temperature.value_}
    });
    return {node, "color"};
}

/**
 * @brief Evaluate a monochromatic light color.
 * @param wavelength Wavelength in nanometers, or a scalar output.
 * @return Linear RGB color output.
 * @throws std::invalid_argument For an invalid socket value.
 * @throws std::out_of_range For a removed or foreign node.
 */
ShaderLink ShaderGraph::Wavelength(ShaderInput wavelength) {
    /*
     * Keep nanometers in the graph until the rendering mode is known.
     */
    const auto node =
        Add(NodeKind::WAVELENGTH,
            {
                {"wavelength", wavelength.value_}
    });
    return {node, "color"};
}

/**
 * @brief Create an oriented Gabor field on the first UV set.
 * @param scale Cells per UV unit.
 * @param frequency Cycles per cell along the wave direction.
 * @param anisotropy Directionality from random at zero to aligned at one.
 * @param angle Wave direction in radians counterclockwise from positive U.
 * @return Value output. The same node also exposes phase and intensity.
 * @throws std::invalid_argument For an invalid socket value.
 * @throws std::out_of_range For a removed or foreign node.
 */
ShaderLink ShaderGraph::Gabor(
    ShaderInput scale,
    ShaderInput frequency,
    ShaderInput anisotropy,
    ShaderInput angle) {
    /*
     * The planar field uses the primary UVs unless a vector is linked later.
     */
    const auto node =
        Add(NodeKind::GABOR,
            {
                {     "scale",      scale.value_},
                { "frequency",  frequency.value_},
                {"anisotropy", anisotropy.value_},
                {     "angle",      angle.value_}
    });
    return {node, "value"};
}

/**
 * @brief Evaluate a three-dimensional Gabor field.
 * @param vector Linked sample position in texture space.
 * @param direction Preferred wave direction before angular perturbation.
 * @param scale Number of cells per coordinate unit.
 * @param frequency Cycles per cell along the wave direction.
 * @param anisotropy Directionality from random at zero to aligned at one.
 * @return Value output. Phase and intensity share this evaluation.
 * @throws std::invalid_argument For an invalid socket value.
 * @throws std::out_of_range For a removed or foreign node.
 */
ShaderLink ShaderGraph::Gabor3D(
    ShaderLink  vector,
    glm::vec3   direction,
    ShaderInput scale,
    ShaderInput frequency,
    ShaderInput anisotropy) {
    /*
     * Choose the spatial kernel and retain the original direction for later edits.
     */
    const auto node =
        Add(NodeKind::GABOR,
            {
                {"dimensions", std::string{"3D"}},
                {    "vector", std::move(vector)},
                { "direction",         direction},
                {     "scale",      scale.value_},
                { "frequency",  frequency.value_},
                {"anisotropy", anisotropy.value_}
    });
    return {node, "value"};
}

/**
 * @brief Sample the closest site of a cellular field.
 * @param scale Number of cells per UV unit.
 * @param randomness Fraction of a cell available for site jitter.
 * @param vector Optional sample point. Empty selects the first UV set.
 * @return Distance. The same producer exposes color and position.
 * @throws std::invalid_argument For incompatible input types.
 * @throws std::out_of_range For a removed or foreign producer.
 */
ShaderLink
ShaderGraph::Voronoi(ShaderInput scale, ShaderInput randomness, const ShaderLink& vector) {
    /*
     * Keeping the UVs explicit makes the default field independent of an
     * importer's generated coordinates and of any object bounding box.
     */
    const auto coordinates = vector.first ? vector : Uv();
    const auto node        = Add(
        NodeKind::VORONOI,
        {
            {    "vector",       coordinates},
            {     "scale",      scale.value_},
            {"randomness", randomness.value_}
    });
    return {node, "value"};
}

/**
 * @brief Repeat texture coordinates around the center of the UV square.
 * @param sides Number of angular segments. Fractional values shorten the final sector.
 * @param roundness Corner fillet fraction, from zero through one.
 * @param normalize Map the tangential coordinate into the unit interval.
 * @param vector Optional Cartesian input. Empty centers the primary UVs on the origin.
 * @return Local segment vector. Other outputs are id, width and rotation.
 * @throws std::invalid_argument For incompatible input types.
 * @throws std::out_of_range For a removed or foreign producer.
 */
ShaderLink ShaderGraph::RadialTiling(
    ShaderInput       sides,
    ShaderInput       roundness,
    bool              normalize,
    const ShaderLink& vector) {
    /*
     * Center the primary UVs only when the caller omitted the input. The
     * explicit transform remains editable and visible in the exported graph.
     */
    auto coordinates = vector;
    if (!coordinates.first) {
        const auto centered =
            Add(NodeKind::VECTOR_MATH,
                {
                    {"operation",       "MULTIPLY_ADD"},
                    {   "vector",                 Uv()},
                    {  "vectorB",         glm::vec3{2}},
                    {  "vectorC", glm::vec3{-1, -1, 0}}
        });
        coordinates = {centered, "vector"};
    }
    const auto node =
        Add(NodeKind::RADIAL_TILING,
            {
                {   "vector",      coordinates},
                {    "sides",     sides.value_},
                {"roundness", roundness.value_},
                {"normalize",        normalize}
    });
    return {node, "vector"};
}

/**
 * @brief Sample fractal noise at a position or over the first UV set.
 * @param scale Frequency in UV space.
 * @param detail Additional noise octaves.
 * @param vector Optional spatial input. Empty selects the primary UVs.
 * @return Reusable value output in this graph.
 * @throws std::invalid_argument For an invalid socket value.
 * @throws std::out_of_range For a removed or foreign node.
 */
ShaderLink ShaderGraph::Noise(ShaderInput scale, ShaderInput detail, const ShaderLink& vector) {
    const auto source = vector.first ? vector : Uv();
    return {
        Add(NodeKind::NOISE,
            {{"scale", scale.value_}, {"detail", detail.value_}, {"vector", source}}
            ),
        "value"
    };
}

/**
 * @brief Sample a gradient field with W as an independently animatable fourth axis.
 * @param w Time or fourth coordinate, before scaling.
 * @param scale Common frequency for all four axes.
 * @param detail Additional noise octaves.
 * @param vector Optional spatial input. Empty selects the primary UVs.
 * @return Reusable value output in this graph.
 * @throws std::invalid_argument For an invalid socket value.
 * @throws std::out_of_range For a removed or foreign node.
 */
ShaderLink ShaderGraph::Noise4D(
    ShaderInput       w,
    ShaderInput       scale,
    ShaderInput       detail,
    const ShaderLink& vector) {
    const auto source = vector.first ? vector : Uv();
    return {
        Add(NodeKind::NOISE,
            {{"dimensions", "4D"},
                              {"scale", scale.value_},
                              {"detail", detail.value_},
                              {"vector", source},
                              {"w", w.value_}}
            ),
        "value"
    };
}

/**
 * @brief Project the primary UVs or a connected position onto a gradient.
 * @param shape LINEAR, QUADRATIC, EASING, DIAGONAL, RADIAL, SPHERICAL or QUADRATIC_SPHERE.
 * @param vector Optional position. Empty selects the primary UVs.
 * @return Reusable scalar factor in the unit interval.
 * @throws std::invalid_argument For an unknown shape or incompatible input.
 * @throws std::out_of_range For a removed or foreign node.
 */
ShaderLink ShaderGraph::Gradient(std::string_view shape, const ShaderLink& vector) {
    const auto source = vector.first ? vector : Uv();
    const auto node =
        Add(NodeKind::GRADIENT,
            {
                { "shape", std::string{shape}},
                {"vector",             source}
    });
    return {node, "value"};
}

/**
 * @brief Convert a scene-linear color to a luminance signal.
 * @param color Linear color, vector or connected signal.
 * @return Scalar output of the RGB to BW node.
 * @throws std::invalid_argument For an incompatible input.
 * @throws std::out_of_range For a removed or foreign node.
 */
ShaderLink ShaderGraph::Luminance(ShaderInput color) {
    return {
        Add(NodeKind::LUMINANCE, {{"color", color.Tint()}}
         ), "value"
    };
}

/**
 * @brief Alternate colors at a connected position shared with other textures.
 * @param a First linear color.
 * @param b Second linear color.
 * @param scale Cells per coordinate unit.
 * @param vector Source coordinates for the pattern.
 * @return Color output. Use Output on the same link to access the value socket.
 * @throws std::invalid_argument For an incompatible input.
 * @throws std::out_of_range For a removed or foreign node.
 */
ShaderLink
ShaderGraph::Checker(ShaderInput a, ShaderInput b, ShaderInput scale, const ShaderLink& vector) {
    const auto node =
        Add(NodeKind::CHECKER,
            {
                {"colorA",     a.Tint()},
                {"colorB",     b.Tint()},
                { "scale", scale.value_},
                {"vector",       vector}
    });
    return {node, "color"};
}

/**
 * @brief Alternate two colors across the first UV set.
 * @param a First linear color.
 * @param b Second linear color.
 * @param scale Cells per UV unit.
 * @return Reusable color output in this graph.
 * @throws std::invalid_argument For an invalid socket value.
 * @throws std::out_of_range For a removed or foreign node.
 */
ShaderLink ShaderGraph::Checker(ShaderInput a, ShaderInput b, ShaderInput scale) {
    return {
        Add(NodeKind::CHECKER,
            {{"colorA", a.Tint()}, {"colorB", b.Tint()}, {"scale", scale.value_}}
            ),
        "color"
    };
}

/**
 * @brief Interpolate two colors with a scalar weight.
 * @param a First linear color.
 * @param b Second linear color.
 * @param factor Amount of the second color.
 * @return Reusable color output in this graph.
 * @throws std::invalid_argument For an invalid socket value.
 * @throws std::out_of_range For a removed or foreign node.
 */
ShaderLink ShaderGraph::Mix(ShaderInput a, ShaderInput b, ShaderInput factor) {
    return {
        Add(NodeKind::MIX_COLOR,
            {{"colorA", a.Tint()}, {"colorB", b.Tint()}, {"factor", factor.value_}}
            ),
        "color"
    };
}

/**
 * @brief Blend two linear colors using a Mix Color mode such as SCREEN.
 * @param a Base color or connected signal.
 * @param b Blend color or connected signal.
 * @param factor Contribution of the blend, clamped to the unit interval.
 * @param mode Catalog mode, editable later with Set on the returned expression.
 * @param saturate Clamp the blended RGB channels to the unit interval.
 * @return Reusable color output in this graph.
 * @throws std::invalid_argument For an unknown mode or invalid socket value.
 * @throws std::out_of_range For a removed or foreign node.
 */
ShaderLink ShaderGraph::Mix(
    ShaderInput      a,
    ShaderInput      b,
    ShaderInput      factor,
    std::string_view mode,
    bool             saturate) {
    const auto node =
        Add(NodeKind::MIX_COLOR,
            {
                {  "colorA",          a.Tint()},
                {  "colorB",          b.Tint()},
                {  "factor",     factor.value_},
                {    "mode", std::string{mode}},
                {"saturate",          saturate}
    });
    return {node, "color"};
}

/**
 * @brief Remap a factor to an ordered list of colors.
 * @param factor Position on the ramp.
 * @param stops At least two ordered color stops.
 * @return Reusable color output in this graph.
 * @throws std::invalid_argument For an invalid socket value.
 * @throws std::out_of_range For a removed or foreign node.
 */
ShaderLink ShaderGraph::Ramp(ShaderInput factor, std::initializer_list<RampStop> stops) {
    const auto node =
        Add(NodeKind::COLOR_RAMP,
            {
                {"factor", factor.value_}
    });
    try {
        SetRamp(node, stops);
    } catch (...) {
        Remove(node);
        throw;
    }
    return {node, "color"};
}

/**
 * @brief Read an image using its own sampler and UV transform.
 * @param texture Shared texture source.
 * @return Reusable color output in this graph.
 * @throws std::invalid_argument For an invalid socket value.
 * @throws std::out_of_range For a removed or foreign node.
 */
ShaderLink ShaderGraph::ImageTexture(std::shared_ptr<const Texture> texture) {
    const auto node = Add(NodeKind::IMAGE);
    try {
        SetImage(node, std::move(texture));
    } catch (...) {
        Remove(node);
        throw;
    }
    return {node, "color"};
}

/**
 * @brief Sample a texture at coordinates produced by another node.
 * @param texture Retained image and sampler. Explicit UVs replace the view transform.
 * @param coordinates Vector output in the current graph. X and Y select the texel.
 * @return Reusable color output. Use Output(image, "alpha") for the separate alpha.
 * @throws std::invalid_argument For an incompatible coordinate output.
 * @throws std::out_of_range For a removed or foreign node.
 */
ShaderLink ShaderGraph::ImageTexture(
    std::shared_ptr<const Texture> texture,
    const ShaderLink&              coordinates) {
    const auto image = ImageTexture(std::move(texture));
    try {
        Connect(coordinates, image, "vector");
    } catch (...) {
        Remove(image.first);
        throw;
    }
    return image;
}

/**
 * @brief Convert a scalar height field into a reusable shading normal.
 * @param height Scalar height or a connected procedural signal.
 * @param distance Height of one unit of signal in world units.
 * @param strength Blend with the smooth normal after computing the slope.
 * @param invert Exchange bumps and recesses.
 * @return Normal output for Diffuse, Principled or Glass.
 * @throws std::invalid_argument For invalid parameters or incompatible signals.
 * @throws std::out_of_range For a removed or foreign node.
 */
ShaderLink ShaderGraph::Bump(ShaderInput height, float distance, float strength, bool invert) {
    // Keep the original height link so strength edits can reuse its derivative map.
    const auto node =
        Add(NodeKind::BUMP,
            {
                {  "height", height.value_},
                {"distance",      distance},
                {"strength",      strength},
                {  "invert",        invert}
    });
    return {node, "normal"};
}

/**
 * @brief Decode a tangent-space texture or procedural color.
 * @param color RGB output in linear data space.
 * @param strength Tangent amplitude and blend with the original normal.
 * @param directX Reverse the green channel for downward Y maps.
 * @return Normal output for Diffuse, Principled or Glass.
 * @throws std::invalid_argument For invalid parameters or incompatible signals.
 * @throws std::out_of_range For a removed or foreign node.
 */
ShaderLink ShaderGraph::NormalMap(const ShaderLink& color, float strength, bool directX) {
    // Store the green-channel convention separately from the image sampler.
    const auto node =
        Add(NodeKind::NORMAL_MAP,
            {
                {     "color",                                       color},
                {  "strength",                                    strength},
                {"convention", std::string{directX ? "DIRECTX" : "OPENGL"}}
    });
    return {node, "normal"};
}

/**
 * @brief Declare reusable emission without publishing a material.
 * @param color Linear RGB or a linked output.
 * @param strength Emission gain before layer weighting.
 * @return Graph-local surface handle for another layer or Compile.
 * @throws std::invalid_argument For a socket or type mismatch.
 * @throws std::out_of_range For foreign or removed nodes.
 */
ShaderNodeId ShaderGraph::EmissionNode(ShaderInput color, ShaderInput strength) {
    return Add(
        NodeKind::EMISSION,
        {
            {   "color",    color.Tint()},
            {"strength", strength.value_}
    });
}

/**
 * @brief Declare a Toon BSDF with a uniform core and linear angular falloff.
 * @param color Linear reflectance or a color link.
 * @param size Core angle as a fraction of a right angle.
 * @param smooth Additional angular width in the same units.
 * @param component DIFFUSE centers on the normal, GLOSSY on the mirror direction.
 * @param normal Optional normal map, bump or Geometry Normal.
 * @return Graph-local closure for composition or compilation.
 * @throws std::invalid_argument For an unknown component or incompatible socket.
 * @throws std::out_of_range For a removed or foreign link.
 */
ShaderNodeId ShaderGraph::ToonNode(
    ShaderInput       color,
    ShaderInput       size,
    ShaderInput       smooth,
    std::string_view  component,
    const ShaderLink& normal) {
    const auto node =
        Add(NodeKind::TOON,
            {
                {    "color",           color.Tint()},
                {     "size",            size.value_},
                {   "smooth",          smooth.value_},
                {"component", std::string{component}}
    });
    return AttachNormal(node, normal);
}

/**
 * @brief Declare a reusable Sheen BSDF for cloth or dust.
 * @param color Linear fiber tint or a color link.
 * @param roughness Fiber spread or a scalar link.
 * @param distribution MICROFIBER uses a transformed cosine, ASHIKHMIN a velvet lobe.
 * @param normal Optional normal map, bump or Geometry Normal.
 * @return A closure for MixShader, AddShader or Compile.
 * @throws std::invalid_argument For an unknown distribution or incompatible socket.
 * @throws std::out_of_range For a removed or foreign link.
 */
ShaderNodeId ShaderGraph::SheenNode(
    ShaderInput       color,
    ShaderInput       roughness,
    std::string_view  distribution,
    const ShaderLink& normal) {
    const auto node =
        Add(NodeKind::SHEEN,
            {
                {       "color",              color.Tint()},
                {   "roughness",          roughness.value_},
                {"distribution", std::string{distribution}}
    });
    return AttachNormal(node, normal);
}

/**
 * @brief Declare uniform absorption in the interior of a closed mesh.
 * @param color Linear RGB tint. White transmits the corresponding wavelengths.
 * @param density Optical density per world unit. Negative densities contribute zero.
 * @return Graph-local volume for SetVolume, MixShader or AddShader.
 * @throws std::invalid_argument For incompatible sockets.
 * @throws std::out_of_range For removed or foreign links.
 */
ShaderNodeId ShaderGraph::VolumeAbsorptionNode(ShaderInput color, ShaderInput density) {
    return Add(
        NodeKind::VOLUME_ABSORPTION,
        {
            {  "color",   color.Tint()},
            {"density", density.value_}
    });
}

/**
 * @brief Declare a reusable homogeneous scattering volume.
 * @param color Linear RGB scattering strength per channel.
 * @param density Nonnegative density per world unit.
 * @param anisotropy Mean scattering cosine. Positive values favor forward scattering.
 * @return Graph-local volume for SetVolume, MixShader or AddShader.
 * @throws std::invalid_argument For incompatible sockets.
 * @throws std::out_of_range For removed or foreign links.
 */
ShaderNodeId
ShaderGraph::VolumeScatterNode(ShaderInput color, ShaderInput density, ShaderInput anisotropy) {
    return Add(
        NodeKind::VOLUME_SCATTER,
        {
            {     "color",      color.Tint()},
            {   "density",    density.value_},
            {"anisotropy", anisotropy.value_}
    });
}

/**
 * @brief Declare a reusable volume with a named phase function.
 * @param color Linear RGB scattering strength.
 * @param density Nonnegative density per world unit.
 * @param phase Angular distribution and its active inputs.
 * @return Graph-local volume for Add Shader, Mix Shader or a material output.
 * @throws std::invalid_argument For incompatible sockets.
 * @throws std::out_of_range For removed or foreign links.
 */
ShaderNodeId
ShaderGraph::VolumeScatterNode(ShaderInput color, ShaderInput density, ScatterPhase phase) {
    return AddVolumeNode(
        NodeKind::VOLUME_SCATTER,
        {
            {  "color",              color.Tint()},
            {"density", std::move(density.value_)}
    },
        std::move(phase));
}

/**
 * @brief Bind only the selected angular sockets on a new volume closure.
 * @param kind Scattering or explicit coefficient node.
 * @param common Coefficients independent of the phase.
 * @param phase Distribution with up to two active scalar operands.
 * @return New node handle after successful validation.
 * @throws std::invalid_argument For incompatible sockets.
 * @throws std::out_of_range For removed or foreign links.
 */
ShaderNodeId ShaderGraph::AddVolumeNode(
    NodeKind                             kind,
    std::initializer_list<ShaderBinding> common,
    ScatterPhase                         phase) {
    const auto id = Add(kind, common);
    try {
        /*
         * The phase selector must be bound before validating dependent ports.
         * Keep the common inputs and optional links in one atomic publication.
         */
        Set(id, "phase", std::string{phase.type_});
        const auto bind = [&](std::string_view name, ShaderInput& input) {
            if (name.empty()) {
                return;
            }
            if (const auto* link = std::get_if<ShaderLink>(&input.value_)) {
                Connect(link->first, link->second, id, name);
            } else {
                Set(id, name, std::get<ShaderValue>(input.value_));
            }
        };
        bind(phase.first_, phase.a_);
        bind(phase.second_, phase.b_);
        return id;
    } catch (...) {
        Remove(id);
        throw;
    }
}

/**
 * @brief Declare a volume closure with independent transport coefficients.
 * @param absorption Nonnegative RGB absorption per world unit.
 * @param scatter Nonnegative RGB scattering per world unit.
 * @param emission Signed linear RGB radiance emitted per world unit.
 * @param phase Angular distribution and its active scalar inputs.
 * @return Editable volume node in the current graph.
 * @throws std::invalid_argument For incompatible sockets.
 * @throws std::out_of_range For removed or foreign links.
 */
ShaderNodeId ShaderGraph::VolumeCoefficientsNode(
    ShaderInput  absorption,
    ShaderInput  scatter,
    ShaderInput  emission,
    ScatterPhase phase) {
    return AddVolumeNode(
        NodeKind::VOLUME_COEFFICIENTS,
        {
            {"absorption", absorption.Vector()},
            {   "scatter",    scatter.Vector()},
            {  "emission",   emission.Vector()}
    },
        std::move(phase));
}

/**
 * @brief Define a medium with independent optical and emission parameters.
 * @param inputs Named values and links in this graph.
 * @return Editable volume node for composition or a direct material output.
 * @throws std::invalid_argument For an incompatible socket or invalid field name.
 * @throws std::out_of_range For removed or foreign links.
 */
ShaderNodeId ShaderGraph::PrincipledVolumeNode(PrincipledVolumeInputs inputs) {
    return Add(
        NodeKind::PRINCIPLED_VOLUME,
        {
            {               "color",                                  inputs.color_.Tint()},
            {             "density",                     std::move(inputs.density_.value_)},
            {          "anisotropy",                  std::move(inputs.anisotropy_.value_)},
            {     "absorptionColor",                       inputs.absorption_color_.Tint()},
            {    "emissionStrength",           std::move(inputs.emission_strength_.value_)},
            {       "emissionColor",                         inputs.emission_color_.Tint()},
            {  "blackbodyIntensity",         std::move(inputs.blackbody_intensity_.value_)},
            {       "blackbodyTint",                         inputs.blackbody_tint_.Tint()},
            {         "temperature",                 std::move(inputs.temperature_.value_)},
            {      "colorAttribute",       ShaderValue{std::move(inputs.color_attribute_)}},
            {    "densityAttribute",     ShaderValue{std::move(inputs.density_attribute_)}},
            {"temperatureAttribute", ShaderValue{std::move(inputs.temperature_attribute_)}}
    });
}

/**
 * @brief Declare an opaque occluder that cuts a matte in the camera image.
 * @return Graph-local closure for MixShader, AddShader or Compile.
 */
ShaderNodeId ShaderGraph::HoldoutNode() {
    return Add(NodeKind::HOLDOUT);
}

/**
 * @brief Declare an untinted transparent surface in this node pool.
 * @return Handle for an editable pass-through branch.
 */
ShaderNodeId ShaderGraph::TransparentNode() {
    return Add(NodeKind::TRANSPARENT);
}

/**
 * @brief Preserve the difference between no destination and the world origin.
 * @param color Linear RGB path multiplier.
 * @param position Optional world position or upstream expression.
 * @param direction World direction, zero for unchanged.
 * @return Reusable portal closure in the current pool.
 * @throws std::invalid_argument For incompatible input sockets.
 * @throws std::out_of_range For removed or foreign links.
 */
ShaderNodeId ShaderGraph::RayPortalNode(
    ShaderInput                color,
    std::optional<ShaderInput> position,
    ShaderInput                direction) {
    if (!position) {
        return Add(
            NodeKind::RAY_PORTAL,
            {
                {    "color",       color.Tint()},
                {"direction", direction.Vector()}
        });
    }
    return Add(
        NodeKind::RAY_PORTAL,
        {
            {    "color",       color.Tint()},
            { "position", position->Vector()},
            {"direction", direction.Vector()}
    });
}

/**
 * @brief Add one query while preserving the distinction between omitted and zero vectors.
 * @param length Maximum ray parameter or a linked scalar.
 * @param direction Optional world direction, defaulting to the current normal.
 * @param position Optional world origin, defaulting to the current hit.
 * @param onlyLocal Search only the current instance.
 * @return Graph-local sockets of the new node.
 * @throws std::invalid_argument For an incompatible input.
 * @throws std::out_of_range For a stale or foreign producer.
 */
RaycastOutputs ShaderGraph::Raycast(
    ShaderInput                length,
    std::optional<ShaderInput> direction,
    std::optional<ShaderInput> position,
    bool                       onlyLocal) {
    /*
     * Submit only authored sockets in a single transaction. An exception
     * while connecting either vector must leave the node pool unchanged.
     */
    const ShaderBinding limit{"length", length.value_};
    const ShaderBinding local{"onlyLocal", onlyLocal};
    const auto          kind = NodeKind::RAYCAST;
    const auto          node = direction && position ? Add(kind,
                                                           {
                                                      limit,
                                                      local,
                                                      { "position",  position->Vector()},
                                                      {"direction", direction->Vector()}
    })
                               : direction ? Add(kind, {limit, local, {"direction", direction->Vector()}})
                               : position ? Add(kind, {limit, local, {"position", position->Vector()}})
                                          : Add(kind, {limit, local});
    return {
        {node,       "isHit"},
        {node,     "selfHit"},
        {node, "hitDistance"},
        {node, "hitPosition"},
        {node,   "hitNormal"}
    };
}

/**
 * @brief Declare a reusable Translucent BSDF for thin, light-scattering surfaces.
 * @param color Scene-linear transmittance or a linked color.
 * @param normal Optional normal or bump link. Omit it to use the mesh normal.
 * @return A graph-local surface handle for MixShader, AddShader or Compile.
 * @throws std::invalid_argument For an invalid socket or link.
 * @throws std::out_of_range For a stale or foreign node.
 */
ShaderNodeId ShaderGraph::TranslucentNode(ShaderInput color, const ShaderLink& normal) {
    return AttachNormal(
        Add(NodeKind::TRANSLUCENT,
            {
                {"color", color.Tint()}
    }),
        normal);
}

/**
 * @brief Declare a reusable diffuse closure.
 * @param color Linear reflectance or a linked output.
 * @param roughness Diffuse roughness in the unit interval.
 * @param normal Optional independent normal or bump signal.
 * @return Graph-local surface handle for another layer or Compile.
 * @throws std::invalid_argument For a socket or type mismatch.
 * @throws std::out_of_range For foreign or removed nodes.
 */
ShaderNodeId
ShaderGraph::DiffuseNode(ShaderInput color, ShaderInput roughness, const ShaderLink& normal) {
    const auto node =
        Add(NodeKind::DIFFUSE,
            {
                {    "color",     color.Tint()},
                {"roughness", roughness.value_}
    });
    return AttachNormal(node, normal);
}

/**
 * @brief Declare a glossy reflector for reuse in shader layers.
 * @param color Scene-linear RGB or a connected signal.
 * @param roughness Perceptual GGX roughness.
 * @param normal Optional Bump or NormalMap output. An empty link keeps the mesh normal.
 * @return Graph-local handle for an independent scattering leaf.
 * @throws std::invalid_argument For an invalid socket value.
 * @throws std::out_of_range For a removed or foreign node.
 */
ShaderNodeId
ShaderGraph::GlossyNode(ShaderInput color, ShaderInput roughness, const ShaderLink& normal) {
    /*
     * Author the glossy closure before validating its optional normal.
     */
    const auto node =
        Add(NodeKind::GLOSSY,
            {
                {    "color",     color.Tint()},
                {"roughness", roughness.value_}
    });
    return AttachNormal(node, normal);
}

/**
 * @brief Declare an F82 metal with independent face and grazing colors.
 * @param color Reflectance at normal incidence.
 * @param roughness Perceptual GGX roughness.
 * @param edgeTint Multiplier of the Schlick reflectance at cosine 1/7.
 * @param normal Optional Bump or NormalMap output.
 * @return Graph-local surface handle for editing and layering.
 * @throws std::invalid_argument For an incompatible input.
 * @throws std::out_of_range For a removed or foreign node.
 */
ShaderNodeId ShaderGraph::MetallicNode(
    ShaderInput       color,
    ShaderInput       roughness,
    ShaderInput       edgeTint,
    const ShaderLink& normal) {
    const auto node =
        Add(NodeKind::METALLIC,
            {
                {"baseColor",     color.Tint()},
                {"roughness", roughness.value_},
                { "edgeTint",  edgeTint.Tint()}
    });
    return AttachNormal(node, normal);
}

/**
 * @brief Declare a conductor from the real and imaginary components of its refractive index.
 * @param ior Real RGB indices of refraction.
 * @param extinction Imaginary RGB extinction coefficients.
 * @param roughness Perceptual GGX roughness.
 * @param normal Optional Bump or NormalMap output.
 * @return Graph-local surface handle for editing and layering.
 * @throws std::invalid_argument For an incompatible input.
 * @throws std::out_of_range For a removed or foreign node.
 */
ShaderNodeId ShaderGraph::ConductorNode(
    ShaderInput       ior,
    ShaderInput       extinction,
    ShaderInput       roughness,
    const ShaderLink& normal) {
    const auto node =
        Add(NodeKind::METALLIC,
            {
                {       "ior",        ior.Vector()},
                {"extinction", extinction.Vector()},
                { "roughness",    roughness.value_}
    });
    SetProperty(node, "fresnelType", std::string{"PHYSICAL_CONDUCTOR"});
    return AttachNormal(node, normal);
}

/**
 * @brief Declare a Principled BSDF for reuse in shader layers.
 * @param color Scene-linear RGB or a connected signal.
 * @param roughness Perceptual roughness.
 * @param metalness Metallic fraction.
 * @param normal Optional Bump or NormalMap output. An empty link keeps the mesh normal.
 * @return Graph-local handle for an independent scattering leaf.
 * @throws std::invalid_argument For an invalid socket value.
 * @throws std::out_of_range For a removed or foreign node.
 */
ShaderNodeId ShaderGraph::PrincipledNode(
    ShaderInput       color,
    ShaderInput       roughness,
    ShaderInput       metalness,
    const ShaderLink& normal) {
    const auto node =
        Add(NodeKind::PRINCIPLED,
            {
                {"baseColor",     color.Tint()},
                {"roughness", roughness.value_},
                {"metalness", metalness.value_}
    });
    return AttachNormal(node, normal);
}

/**
 * @brief Declare a tinted glass boundary for reuse in shader layers.
 * @details Set distribution to BECKMANN, GGX or MULTI_GGX (default) with SetProperty.
 * Both optical parameters accept live connections, including independent UV signals.
 * @param color Scene-linear RGB or a connected signal.
 * @param roughness Surface roughness.
 * @param ior Relative index of refraction.
 * @param normal Optional Bump or NormalMap output. An empty link keeps the mesh normal.
 * @return Graph-local handle for an independent scattering leaf.
 * @throws std::invalid_argument For an invalid socket value.
 * @throws std::out_of_range For a removed or foreign node.
 */
ShaderNodeId ShaderGraph::GlassNode(
    ShaderInput       color,
    ShaderInput       roughness,
    ShaderInput       ior,
    const ShaderLink& normal) {
    const auto node =
        Add(NodeKind::GLASS,
            {
                {    "color",     color.Tint()},
                {"roughness", roughness.value_},
                {      "ior",       ior.value_}
    });
    return AttachNormal(node, normal);
}

/**
 * @brief Declare a purely refractive boundary for reuse in shader layers.
 * @details The distribution defaults to BECKMANN. Select GGX with SetProperty on the node.
 * @param color Scene-linear RGB or a connected signal.
 * @param roughness Surface roughness.
 * @param ior Relative index of refraction.
 * @param normal Optional Bump or NormalMap output. An empty link keeps the mesh normal.
 * @return Graph-local handle for an independent scattering leaf.
 * @throws std::invalid_argument For an invalid socket value.
 * @throws std::out_of_range For a removed or foreign node.
 */
ShaderNodeId ShaderGraph::RefractionNode(
    ShaderInput       color,
    ShaderInput       roughness,
    ShaderInput       ior,
    const ShaderLink& normal) {
    const auto node =
        Add(NodeKind::REFRACTION,
            {
                {    "color",     color.Tint()},
                {"roughness", roughness.value_},
                {      "ior",       ior.value_}
    });
    return AttachNormal(node, normal);
}

/**
 * @brief Crossfade two closures with a clamped weight.
 * @param first Surface selected at zero.
 * @param second Surface selected at one.
 * @param factor Constant or connected blend factor.
 * @return Graph-local surface handle for another layer or Compile.
 * @throws std::invalid_argument For a socket or type mismatch.
 * @throws std::out_of_range For foreign or removed nodes.
 */
ShaderNodeId ShaderGraph::MixShader(ShaderNodeId first, ShaderNodeId second, ShaderInput factor) {
    return Add(
        NodeKind::MIX_SURFACE,
        {
            { "first",  ClosureLink(first)},
            {"second", ClosureLink(second)},
            {"factor",       factor.value_}
    });
}

/**
 * @brief Sum two closure contributions without normalization.
 * @param first First surface node.
 * @param second Second surface node.
 * @return Graph-local surface handle for another layer or Compile.
 * @throws std::invalid_argument For a socket or type mismatch.
 * @throws std::out_of_range For foreign or removed nodes.
 */
ShaderNodeId ShaderGraph::AddShader(ShaderNodeId first, ShaderNodeId second) {
    return Add(
        NodeKind::ADD_SURFACE,
        {
            { "first",  ClosureLink(first)},
            {"second", ClosureLink(second)}
    });
}

/**
 * @brief Create a self-illuminated material.
 * @param color Scene-linear RGB or a connected signal.
 * @param strength Radiance multiplier.
 * @return Immutable material snapshot ready for a mesh.
 * @throws std::invalid_argument For an invalid socket value.
 * @throws std::domain_error For an unsupported material expression.
 * @throws std::out_of_range For a removed or foreign node.
 */
MeshMaterial ShaderGraph::Emission(ShaderInput color, ShaderInput strength) {
    return Compile(EmissionNode(std::move(color), std::move(strength)));
}

/**
 * @brief Publish a Toon BSDF, using diffuse shading for the realtime variant.
 * @param color Linear reflectance or a color link.
 * @param size Core angle as a fraction of a right angle.
 * @param smooth Additional angular width in the same units.
 * @param component DIFFUSE centers on the normal, GLOSSY on the mirror direction.
 * @param normal Optional normal map, bump or Geometry Normal.
 * @return An immutable mesh material.
 * @throws std::invalid_argument For an unknown component or incompatible socket.
 * @throws std::out_of_range For a removed or foreign link.
 */
MeshMaterial ShaderGraph::Toon(
    ShaderInput       color,
    ShaderInput       size,
    ShaderInput       smooth,
    std::string_view  component,
    const ShaderLink& normal) {
    return Compile(
        ToonNode(std::move(color), std::move(size), std::move(smooth), component, normal));
}

/**
 * @brief Publish a Sheen BSDF with a diffuse realtime variant.
 * @param color Linear fiber tint or a color link.
 * @param roughness Fiber spread or a scalar link.
 * @param distribution MICROFIBER uses a transformed cosine, ASHIKHMIN a velvet lobe.
 * @param normal Optional normal map, bump or Geometry Normal.
 * @return An immutable surface material.
 * @throws std::invalid_argument For an unknown distribution or incompatible socket.
 * @throws std::out_of_range For a removed or foreign link.
 */
MeshMaterial ShaderGraph::Sheen(
    ShaderInput       color,
    ShaderInput       roughness,
    std::string_view  distribution,
    const ShaderLink& normal) {
    return Compile(SheenNode(std::move(color), std::move(roughness), distribution, normal));
}

/**
 * @brief Create a camera matte that still writes depth and casts shadows.
 * @return An immutable holdout material.
 */
MeshMaterial ShaderGraph::Holdout() {
    return Compile(HoldoutNode());
}

/**
 * @brief Publish a surface with no optical or geometric coverage.
 * @return Immutable snapshot of an untinted transparent branch.
 */
MeshMaterial ShaderGraph::Transparent() {
    return Compile(TransparentNode());
}

/**
 * @brief Compile a standalone portal while retaining the editable graph.
 * @param color Transmission tint or linked output.
 * @param position Optional world-space destination.
 * @param direction Outgoing world vector. Zero preserves the incoming ray.
 * @return Immutable material snapshot for either renderer.
 * @throws std::invalid_argument For incompatible input sockets.
 * @throws std::out_of_range For removed or foreign links.
 * @throws std::domain_error For unsupported expressions.
 */
MeshMaterial ShaderGraph::RayPortal(
    ShaderInput                color,
    std::optional<ShaderInput> position,
    ShaderInput                direction) {
    return Compile(RayPortalNode(std::move(color), std::move(position), std::move(direction)));
}

/**
 * @brief Create a two-sided diffuse transmitter, such as paper lit from behind.
 * @param color Scene-linear transmittance or a linked color.
 * @param normal Optional normal or bump link. Omit it to use the mesh normal.
 * @return An immutable material snapshot with full coverage.
 * @throws std::invalid_argument For an invalid socket or link.
 * @throws std::out_of_range For a stale or foreign node.
 * @throws std::domain_error For an unsupported material expression.
 */
MeshMaterial ShaderGraph::Translucent(ShaderInput color, const ShaderLink& normal) {
    return Compile(TranslucentNode(std::move(color), normal));
}

/**
 * @brief Create a diffuse material.
 * @param color Scene-linear RGB or a connected signal.
 * @param roughness Diffuse roughness.
 * @param normal Optional Bump or NormalMap output. An empty link keeps the mesh normal.
 * @return Immutable material snapshot ready for a mesh.
 * @throws std::invalid_argument For an invalid socket value.
 * @throws std::domain_error For an unsupported material expression.
 * @throws std::out_of_range For a removed or foreign node.
 */
MeshMaterial
ShaderGraph::Diffuse(ShaderInput color, ShaderInput roughness, const ShaderLink& normal) {
    return Compile(DiffuseNode(std::move(color), std::move(roughness), normal));
}

/**
 * @brief Create a constant-tint glossy reflector with multiple scattering.
 * @param color Scene-linear RGB or a connected signal.
 * @param roughness Perceptual GGX roughness.
 * @param normal Optional Bump or NormalMap output. An empty link keeps the mesh normal.
 * @return Immutable material snapshot ready for a mesh.
 * @throws std::invalid_argument For an invalid socket value.
 * @throws std::domain_error For an unsupported material expression.
 * @throws std::out_of_range For a removed or foreign node.
 */
MeshMaterial
ShaderGraph::Glossy(ShaderInput color, ShaderInput roughness, const ShaderLink& normal) {
    return Compile(GlossyNode(std::move(color), std::move(roughness), normal));
}

/**
 * @brief Publish an F82 metal with independent face and grazing colors.
 * @param color Reflectance at normal incidence.
 * @param roughness Perceptual GGX roughness.
 * @param edgeTint Multiplier of the Schlick reflectance at cosine 1/7.
 * @param normal Optional Bump or NormalMap output.
 * @return Immutable snapshot for a mesh.
 * @throws std::domain_error For an unsupported material expression.
 * @throws std::invalid_argument For an incompatible input.
 * @throws std::out_of_range For a removed or foreign node.
 */
MeshMaterial ShaderGraph::Metallic(
    ShaderInput       color,
    ShaderInput       roughness,
    ShaderInput       edgeTint,
    const ShaderLink& normal) {
    return Compile(
        MetallicNode(std::move(color), std::move(roughness), std::move(edgeTint), normal));
}

/**
 * @brief Create a metallic-roughness material.
 * @param color Scene-linear RGB or a connected signal.
 * @param roughness Perceptual roughness.
 * @param metalness Metallic fraction.
 * @param normal Optional Bump or NormalMap output. An empty link keeps the mesh normal.
 * @return Immutable material snapshot ready for a mesh.
 * @throws std::invalid_argument For an invalid socket value.
 * @throws std::domain_error For an unsupported material expression.
 * @throws std::out_of_range For a removed or foreign node.
 */
MeshMaterial ShaderGraph::Principled(
    ShaderInput       color,
    ShaderInput       roughness,
    ShaderInput       metalness,
    const ShaderLink& normal) {
    return Compile(
        PrincipledNode(std::move(color), std::move(roughness), std::move(metalness), normal));
}

/**
 * @brief Create a tinted glass boundary.
 * @param color Scene-linear RGB or a connected signal.
 * @param roughness Surface roughness.
 * @param ior Relative index of refraction.
 * @param normal Optional Bump or NormalMap output. An empty link keeps the mesh normal.
 * @return Immutable material snapshot ready for a mesh.
 * @throws std::invalid_argument For an invalid socket value.
 * @throws std::domain_error For an unsupported material expression.
 * @throws std::out_of_range For a removed or foreign node.
 */
MeshMaterial ShaderGraph::Glass(
    ShaderInput       color,
    ShaderInput       roughness,
    ShaderInput       ior,
    const ShaderLink& normal) {
    return Compile(GlassNode(std::move(color), std::move(roughness), std::move(ior), normal));
}

/**
 * @brief Create a purely refractive boundary.
 * @details The distribution defaults to BECKMANN. Select GGX with SetProperty on the node.
 * @param color Scene-linear RGB or a connected signal.
 * @param roughness Surface roughness.
 * @param ior Relative index of refraction.
 * @param normal Optional Bump or NormalMap output. An empty link keeps the mesh normal.
 * @return Immutable material snapshot ready for a mesh.
 * @throws std::invalid_argument For an invalid socket value.
 * @throws std::domain_error For an unsupported material expression.
 * @throws std::out_of_range For a removed or foreign node.
 */
MeshMaterial ShaderGraph::Refraction(
    ShaderInput       color,
    ShaderInput       roughness,
    ShaderInput       ior,
    const ShaderLink& normal) {
    return Compile(RefractionNode(std::move(color), std::move(roughness), std::move(ior), normal));
}

/**
 * @brief Attach a homogeneous medium and publish the material.
 * @param color Linear RGB tint or a uniform color expression.
 * @param density Absorption density in inverse world units.
 * @return Immutable medium with the current surface, or an invisible boundary without one.
 * @throws std::logic_error For invalid links or varying coefficients.
 */
MeshMaterial ShaderGraph::VolumeAbsorption(ShaderInput color, ShaderInput density) {
    return Compile(VolumeAbsorptionNode(std::move(color), std::move(density)));
}

/**
 * @brief Create a closed fog boundary with a Henyey-Greenstein phase.
 * @param color Linear RGB scattering strength per channel.
 * @param density Nonnegative density per world unit.
 * @param anisotropy Mean scattering cosine. Positive values favor forward scattering.
 * @return Material retaining the compiled volume graph.
 * @throws std::invalid_argument For incompatible sockets.
 * @throws std::out_of_range For removed or foreign links.
 * @throws std::domain_error For unsupported volume expressions.
 */
MeshMaterial
ShaderGraph::VolumeScatter(ShaderInput color, ShaderInput density, ShaderInput anisotropy) {
    return Compile(VolumeScatterNode(std::move(color), std::move(density), std::move(anisotropy)));
}

/**
 * @brief Create a scattering medium with a named phase function.
 * @param color Linear RGB scattering strength.
 * @param density Nonnegative density per world unit.
 * @param phase Angular distribution and its active inputs.
 * @return Frozen volume-only material ready for a closed mesh.
 * @throws std::invalid_argument For incompatible sockets.
 * @throws std::out_of_range For removed or foreign links.
 * @throws std::domain_error For unsupported volume expressions.
 */
MeshMaterial
ShaderGraph::VolumeScatter(ShaderInput color, ShaderInput density, ScatterPhase phase) {
    return Compile(VolumeScatterNode(std::move(color), std::move(density), std::move(phase)));
}

/**
 * @brief Publish an absorbing, scattering and emitting medium for a closed mesh.
 * @param absorption Nonnegative RGB absorption per world unit.
 * @param scatter Nonnegative RGB scattering per world unit.
 * @param emission Signed linear RGB radiance emitted per world unit.
 * @param phase Angular distribution and its active scalar inputs.
 * @return Immutable volume-only material.
 * @throws std::invalid_argument For incompatible sockets.
 * @throws std::out_of_range For removed or foreign links.
 * @throws std::domain_error For invalid or spatially varying coefficients.
 */
MeshMaterial ShaderGraph::VolumeCoefficients(
    ShaderInput  absorption,
    ShaderInput  scatter,
    ShaderInput  emission,
    ScatterPhase phase) {
    return Compile(VolumeCoefficientsNode(
        std::move(absorption), std::move(scatter), std::move(emission), std::move(phase)));
}

/**
 * @brief Publish an absorbing, scattering and thermally emitting volume.
 * @param inputs Named values and links in this graph.
 * @return Immutable material for a closed mesh.
 * @throws std::invalid_argument For an incompatible socket or invalid field name.
 * @throws std::out_of_range For removed or foreign links.
 * @throws std::domain_error For unrepresentable or spatially varying coefficients.
 */
MeshMaterial ShaderGraph::PrincipledVolume(PrincipledVolumeInputs inputs) {
    return Compile(PrincipledVolumeNode(std::move(inputs)));
}

/**
 * @brief Attach an optional normal to a reusable surface closure.
 * @param node Newly created surface node owned by this graph.
 * @param normal Optional normal link from this graph.
 * @return Node with a validated normal binding.
 * @throws std::invalid_argument For an incompatible output socket.
 * @throws std::out_of_range For a removed or foreign node.
 * @throws std::domain_error For an unsupported closure.
 */
ShaderNodeId ShaderGraph::AttachNormal(ShaderNodeId node, const ShaderLink& normal) {
    if (normal.first || !normal.second.empty()) {
        try {
            Connect(normal.first, normal.second, node, "normal");
        } catch (...) {
            Remove(node);
            throw;
        }
    }
    return node;
}

}
