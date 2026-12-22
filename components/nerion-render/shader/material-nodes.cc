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
