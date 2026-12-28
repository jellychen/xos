/**
 * @file shader-graph.h
 * @brief Author and freeze a directed acyclic material graph.
 */

#ifndef NXR_NERION_RENDER_SHADER_SHADER_GRAPH_H
#define NXR_NERION_RENDER_SHADER_SHADER_GRAPH_H

#include "node-kind.h"
#include "ambient-occlusion-outputs.h"
#include "raycast-outputs.h"
#include "geometry-outputs.h"
#include "attribute-outputs.h"
#include "object-info-outputs.h"
#include "vertex-color-outputs.h"
#include "../svm/bake-cache.h"
#include "shader-node.h"
#include "shader-input.h"
#include "scatter-phase.h"
#include "principled-volume-inputs.h"
#include "../scene/material/surface.h"
#include "../scene/ibl/world-lighting.h"

#include <array>
#include <initializer_list>
#include <optional>
#include <span>
#include <string_view>
#include <unordered_map>
#include <utility>
#include <vector>

namespace XOS::Nerion {

/**
 * @brief A socket default, property, constant output or connection in a node declaration.
 */
using ShaderBinding = std::pair<std::string_view, std::variant<ShaderValue, ShaderLink>>;

namespace Detail {
struct CompiledGraph;
struct WorldCache;
struct GroupState;
class GroupBuilder;
}

/**
 * @brief Own a material output and its editable node network on a single authoring thread.
 * @details Share the compiled MeshMaterial with any number of meshes. Recompile after edits.
 * @code
 * ShaderGraph graph;
 * const auto edge = graph.Facing();
 * const auto paint = graph.Mix({0.1f, 0.2f, 0.7f}, {1, 0.8f, 0.2f}, edge);
 * mesh.SetMaterial(graph.Principled(paint, 0.3f));
 * graph.Set(edge, "blend", 0.7f);
 * mesh.SetMaterial(graph.Compile());
 * @endcode
 */
class ShaderGraph final {
public:

    /**
     * @brief Create an empty material with one permanent output.
     * @param pool Optional shared pool. An empty handle creates a private pool.
     */
    explicit ShaderGraph(std::shared_ptr<ShaderNodePool> pool = {});

    /**
     * @brief Release pool entries and private caches without invalidating published snapshots.
     */
    ~ShaderGraph();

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
    [[nodiscard]] ShaderLink
    Math(std::string_view operation, ShaderInput a, ShaderInput b = 0.5f, ShaderInput c = 0.5f);

    /**
     * @brief Combine three scalar expressions into a reusable color.
     * @param red Linear red component.
     * @param green Linear green component.
     * @param blue Linear blue component.
     * @return Color output of the new node.
     * @throws std::invalid_argument For unsupported operations or input types.
     * @throws std::out_of_range For foreign or removed nodes.
     */
    [[nodiscard]] ShaderLink Rgb(ShaderInput red, ShaderInput green, ShaderInput blue);

    /**
     * @brief Combine three scalar expressions into a vector.
     * @param x First component.
     * @param y Second component.
     * @param z Third component.
     * @return Vector output of the new node.
     * @throws std::invalid_argument For unsupported operations or input types.
     * @throws std::out_of_range For foreign or removed nodes.
     */
    [[nodiscard]] ShaderLink Xyz(ShaderInput x, ShaderInput y, ShaderInput z);

    /**
     * @brief Read individual components from one shared color producer.
     * @param color Linear RGB value or output.
     * @return Red, green and blue outputs in order.
     * @throws std::invalid_argument For unsupported operations or input types.
     * @throws std::out_of_range For foreign or removed nodes.
     */
    [[nodiscard]] std::array<ShaderLink, 3> SplitRgb(ShaderInput color);

    /**
     * @brief Read individual components from one shared vector producer.
     * @param vector Three component value or output.
     * @return X, Y and Z outputs in order.
     * @throws std::invalid_argument For unsupported operations or input types.
     * @throws std::out_of_range For foreign or removed nodes.
     */
    [[nodiscard]] std::array<ShaderLink, 3> SplitXyz(ShaderInput vector);

    /**
     * @brief Apply a color exponent while preserving signed input channels.
     * @param color Scene-linear color or connected output.
     * @param gamma Power applied to positive channels. Zero returns white.
     * @return Corrected color output.
     * @throws std::invalid_argument For invalid arguments or incompatible signals.
     * @throws std::out_of_range For a removed or foreign node.
     */
    [[nodiscard]] ShaderLink Gamma(ShaderInput color, ShaderInput gamma = 1.f);

    /**
     * @brief Adjust a color in HSV space and blend it with the original.
     * @param color Scene-linear color or connected output.
     * @param hue Hue shift in turns with 0.5 as the neutral value.
     * @param saturation Saturation multiplier.
     * @param value Brightness multiplier.
     * @param factor Amount of the adjusted color.
     * @return Corrected color output.
     * @throws std::invalid_argument For invalid arguments or incompatible signals.
     * @throws std::out_of_range For a removed or foreign node.
     */
    [[nodiscard]] ShaderLink HueSaturation(
        ShaderInput color,
        ShaderInput hue        = 0.5f,
        ShaderInput saturation = 1.f,
        ShaderInput value      = 1.f,
        ShaderInput factor     = 1.f);

    /**
     * @brief Transform texture coordinates, positions, directions or normals.
     * @param vector Input coordinates or connected field.
     * @param offset Translation for POINT or TEXTURE.
     * @param rotation XYZ angles in radians.
     * @param scale Per-axis or uniform scale.
     * @param transform POINT, TEXTURE, VECTOR or NORMAL.
     * @return Transformed vector.
     * @throws std::invalid_argument For invalid arguments or incompatible signals.
     * @throws std::out_of_range For a removed or foreign node.
     */
    [[nodiscard]] ShaderLink Mapping(
        ShaderInput      vector,
        ShaderInput      offset    = 0.f,
        ShaderInput      rotation  = 0.f,
        ShaderInput      scale     = 1.f,
        std::string_view transform = "POINT");

    /**
     * @brief Rotate a point around an axis through a pivot.
     * @param vector Point to rotate.
     * @param angle Angle in radians.
     * @param axis Axis direction, defaulting to positive Z.
     * @param center Pivot in the same space as the point.
     * @return Rotated vector.
     * @throws std::invalid_argument For invalid arguments or incompatible signals.
     * @throws std::out_of_range For a removed or foreign node.
     */
    [[nodiscard]] ShaderLink Rotate(
        ShaderInput vector,
        ShaderInput angle,
        ShaderInput axis   = glm::vec3{0, 0, 1},
        ShaderInput center = 0.f);

    /**
     * @brief Rotate a point around a pivot using XYZ Euler angles.
     * @param vector Point to rotate.
     * @param rotation XYZ angles in radians.
     * @param center Pivot in the same space as the point.
     * @param invert Apply the inverse transformation in reverse order.
     * @return Rotated vector.
     * @throws std::invalid_argument For invalid arguments or incompatible signals.
     * @throws std::out_of_range For a removed or foreign node.
     */
    [[nodiscard]] ShaderLink RotateEuler(
        ShaderInput vector,
        ShaderInput rotation,
        ShaderInput center = 0.f,
        bool        invert = false);

    /**
     * @brief Measure the alignment of a normal with an authored direction.
     * @param normal Normal to compare.
     * @param direction Reference direction in the same space.
     * @return Signed dot product. Use Output with normal to reuse the reference direction.
     * @throws std::invalid_argument For invalid arguments or incompatible signals.
     * @throws std::out_of_range For a removed or foreign node.
     */
    [[nodiscard]] ShaderLink NormalDot(
        ShaderInput normal,
        glm::vec3   direction = glm::vec3{0, 0, 1});

    /**
     * @brief Apply a curve with a common handle type to a scalar.
     * @param value Source signal.
     * @param points Increasing control points, copied into the node.
     * @param factor Weight of the adjusted signal.
     * @param handle Initial mode of every point. Individual points can be changed later.
     * @return Adjusted value output.
     * @throws std::invalid_argument For invalid arguments or incompatible signals.
     * @throws std::out_of_range For a removed or foreign node.
     */
    [[nodiscard]] ShaderLink FloatCurve(
        ShaderInput                value,
        std::span<const glm::vec2> points,
        ShaderInput                factor = 1.f,
        CurveHandle                handle = CurveHandle::VECTOR);

    /**
     * @brief Apply a curve with a common handle type to the combined RGB channels.
     * @param color Source signal.
     * @param points Increasing control points, copied into the node.
     * @param factor Weight of the adjusted signal.
     * @param handle Initial mode of every point. Individual points can be changed later.
     * @return Adjusted color output.
     * @throws std::invalid_argument For invalid arguments or incompatible signals.
     * @throws std::out_of_range For a removed or foreign node.
     */
    [[nodiscard]] ShaderLink ColorCurve(
        ShaderInput                color,
        std::span<const glm::vec2> points,
        ShaderInput                factor = 1.f,
        CurveHandle                handle = CurveHandle::VECTOR);

    /**
     * @brief Apply a curve with a common handle type to each XYZ component.
     * @param vector Source signal.
     * @param points Increasing control points, copied into the node.
     * @param factor Weight of the adjusted signal.
     * @param handle Initial mode of every point. Individual points can be changed later.
     * @return Adjusted vector output.
     * @throws std::invalid_argument For invalid arguments or incompatible signals.
     * @throws std::out_of_range For a removed or foreign node.
     */
    [[nodiscard]] ShaderLink VectorCurve(
        ShaderInput                vector,
        std::span<const glm::vec2> points,
        ShaderInput                factor = 1.f,
        CurveHandle                handle = CurveHandle::VECTOR);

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
    [[nodiscard]] ShaderLink
    VectorMath(std::string_view operation, ShaderInput a, ShaderInput b = 0.f, ShaderInput c = 0.f);

    /**
     * @brief Convert a live vector using the placement and camera at submission.
     * @param vector Three components or an output from this graph.
     * @param from Source space, WORLD, OBJECT or CAMERA.
     * @param to Destination space, WORLD, OBJECT or CAMERA.
     * @param type VECTOR for a direction, POINT for a location or NORMAL for a surface normal.
     * @return Vector output. In CAMERA space positive Z points away from the eye.
     * @throws std::invalid_argument For an invalid space, type or socket.
     * @throws std::out_of_range For foreign or removed nodes.
     * @code
     * auto local = graph.VectorTransform(graph.Geometry().position_, "WORLD", "OBJECT", "POINT");
     * auto height = graph.SplitXyz(local)[1];
     * @endcode
     */
    [[nodiscard]] ShaderLink VectorTransform(
        ShaderInput      vector,
        std::string_view from = "WORLD",
        std::string_view to   = "OBJECT",
        std::string_view type = "VECTOR");

    /**
     * @brief Turn a height signal into a signed offset along the surface normal.
     * @param height Sample before subtracting the neutral level.
     * @param midlevel Height that produces zero displacement.
     * @param scale Distance per unit of height in the selected space.
     * @param space OBJECT includes the instance scale. WORLD uses scene units.
     * @param normal Optional world-space normal link. Defaults to the shading normal.
     * @return Reusable world-space vector socket. Geometry remains unchanged.
     * @throws std::invalid_argument For an unknown space or incompatible socket.
     * @throws std::out_of_range For a removed or foreign input.
     * @code
     * auto offset = graph.Displacement(graph.Facing(), 0.5f, 0.1f);
     * auto position = graph.VectorMath("ADD", graph.Geometry().position_, offset);
     * @endcode
     */
    [[nodiscard]] ShaderLink Displacement(
        ShaderInput       height   = 0.f,
        ShaderInput       midlevel = 0.5f,
        ShaderInput       scale    = 0.01f,
        std::string_view  space    = "OBJECT",
        const ShaderLink& normal   = {});

    /**
     * @brief Offset a surface sample along three independent axes.
     * @param vector RGB or linked input. Tangent space uses tangent, normal and bitangent order.
     * @param midlevel Value subtracted from every channel.
     * @param scale Signed distance per unit after subtracting the neutral value.
     * @param space TANGENT for the active UV frame, OBJECT or WORLD.
     * @return World-space vector for further graph operations. Mesh vertices are unchanged.
     * @throws std::invalid_argument For an unknown space or incompatible input.
     * @throws std::out_of_range For a missing producer.
     * @code
     * auto offset = graph.VectorDisplacement({0.7f, 0.4f, 0.1f}, 0.5f, 0.2f);
     * auto sample = graph.VectorMath("ADD", graph.Geometry().position_, offset);
     * @endcode
     */
    [[nodiscard]] ShaderLink VectorDisplacement(
        ShaderInput      vector   = Color{0.8f, 0.8f, 0.8f},
        ShaderInput      midlevel = 0.f,
        ShaderInput      scale    = 0.01f,
        std::string_view space    = "TANGENT");

    /**
     * @brief Add two scalar signals or numbers.
     * @param a First operand.
     * @param b Second operand.
     * @return Reusable sum.
     */
    [[nodiscard]] ShaderLink Sum(ShaderInput a, ShaderInput b) {
        return Math("ADD", std::move(a), std::move(b));
    }

    /**
     * @brief Scale a signal or multiply two signals.
     * @param a First factor.
     * @param b Second factor.
     * @return Reusable product.
     */
    [[nodiscard]] ShaderLink Multiply(ShaderInput a, ShaderInput b) {
        return Math("MULTIPLY", std::move(a), std::move(b));
    }

    /**
     * @brief Create a Geometry input usable in surface expressions and mix factors.
     * @return Named links to the live shading point. No mesh or camera is needed at creation.
     * @code
     * auto hit = graph.Geometry();
     * auto slope = graph.SplitXyz(hit.normal_)[1];
     * mesh->SetMaterial(graph.Emission(graph.Multiply(slope, 0.5f)));
     * @endcode
     */
    [[nodiscard]] GeometryOutputs Geometry();

    /**
     * @brief Mask the edges of shaded triangles without changing the draw topology.
     * @param size Full band width in world units or pixels. Accepts a scalar link.
     * @param usePixelSize Select screen-relative widths instead of world units.
     * @return Scalar factor, one on an edge and zero in the interior.
     * @throws std::invalid_argument For an invalid width input.
     * @throws std::out_of_range For an expired link.
     * @code
     * auto edges = graph.Wireframe(1.5f, true);
     * mesh->SetMaterial(graph.Emission(edges));
     * @endcode
     */
    [[nodiscard]] ShaderLink Wireframe(ShaderInput size = 0.01f, bool usePixelSize = false);

    /**
     * @brief Round the shading normal at edges without changing the mesh silhouette.
     * @param radius World-space radius or a live scalar input. Nonpositive values disable
     * smoothing.
     * @param samples Number of disk probes per path vertex, from 2 through 128.
     * @param normal Optional world normal receiving the smoothing offset.
     * @return Signed normal socket. Rasterization passes through the original normal.
     * @throws std::invalid_argument For invalid samples or incompatible socket values.
     * @throws std::out_of_range For a stale producer.
     * @code
     * auto edge = graph.Bevel(0.04f, 8);
     * auto sheen = graph.Fresnel(1.45f, edge);
     * @endcode
     */
    [[nodiscard]] ShaderLink Bevel(
        ShaderInput                radius  = 0.05f,
        unsigned                   samples = 4,
        std::optional<ShaderInput> normal  = std::nullopt);

    /**
     * @brief Trace a material ray from the current surface or a supplied position.
     * @param length Upper limit on the ray parameter. Nonpositive values always miss.
     * @param direction Optional world direction. Defaults to the shading normal.
     * @param position Optional world origin. Defaults to the shading position.
     * @param onlyLocal Limit the search to this instance of the current object.
     * @return Five links from one node, valid for this graph.
     * @throws std::invalid_argument For an incompatible input.
     * @throws std::out_of_range For a stale or foreign producer.
     * @code
     * auto hit = graph.Raycast(0.25f);
     * mesh->SetMaterial(graph.Emission(hit.is_hit_));
     * @endcode
     */
    [[nodiscard]] RaycastOutputs Raycast(
        ShaderInput                length    = 1.f,
        std::optional<ShaderInput> direction = std::nullopt,
        std::optional<ShaderInput> position  = std::nullopt,
        bool                       onlyLocal = false);

    /**
     * @brief Measure the visible hemisphere at a shading point.
     * @param distance Maximum travel in world units. An unlinked zero selects the scene radius
     * on paths. Nonpositive values supplied by a connection give full visibility.
     * @param color Linear tint or connected expression.
     * @param normal Optional world direction. Omit to use the shading normal at each hit.
     * @param samples Number of directions per hit, from 1 through 128.
     * @param inside Reverse the hemisphere before sampling.
     * @param onlyLocal Restrict path queries to the current object instance.
     * @return Linked tinted color and scalar visibility from one node.
     * @throws std::invalid_argument For an incompatible socket or sample count.
     * @throws std::out_of_range For an invalid producer handle.
     * @code
     * auto ao = graph.AmbientOcclusion(0.3f, {0.8f, 0.4f, 0.1f});
     * mesh->SetMaterial(graph.Emission(ao.color_));
     * @endcode
     */
    [[nodiscard]] AmbientOcclusionOutputs AmbientOcclusion(
        ShaderInput                distance  = 1.f,
        ShaderInput                color     = 1.f,
        std::optional<ShaderInput> normal    = std::nullopt,
        unsigned                   samples   = 16,
        bool                       inside    = false,
        bool                       onlyLocal = false);

    /**
     * @brief Share an Object Info source between graph expressions.
     * @return All six sockets, resolved when the scene records each placement.
     * @code
     * auto info = graph.ObjectInfo();
     * mesh->object_color_ = {0.8f, 0.2f, 0.1f, 1.f};
     * mesh->SetMaterial(graph.Diffuse(info.color_));
     * @endcode
     */
    [[nodiscard]] ObjectInfoOutputs ObjectInfo();

    /**
     * @brief Read a named value at the current surface.
     * @param name Attribute name. Geometry uses the mesh's own names.
     * @param source GEOMETRY, OBJECT, INSTANCER or VIEW_LAYER.
     * @return Four sockets referencing a single pooled node.
     * @throws std::invalid_argument For an invalid source or embedded null.
     * @code
     * mesh->attributes_.Set("heat", 0.75f);
     * const auto heat = graph.Attribute("heat", "OBJECT");
     * mesh->SetMaterial(graph.Emission(heat.color_));
     * @endcode
     */
    [[nodiscard]] AttributeOutputs Attribute(
        std::string_view name,
        std::string_view source = "GEOMETRY");

    /**
     * @brief Read a mesh color attribute at shading time.
     * @param layerName Name copied into the node. Empty selects the active color stream.
     * @return Independent linear RGB and alpha links from a single node.
     * @throws std::invalid_argument For a layer name containing a null byte.
     */
    [[nodiscard]] VertexColorOutputs VertexColor(std::string_view layerName = {});

    /**
     * @brief Generate a radial tangent around a local axis.
     * @param axis Rotation axis X, Y or Z in generated coordinates.
     * @return World-space direction on the shading plane.
     * @throws std::invalid_argument For an unknown axis.
     * @code
     * auto flow = graph.Tangent("Y");
     * auto stripe = graph.SplitXyz(flow)[0];
     * @endcode
     */
    [[nodiscard]] ShaderLink Tangent(std::string_view axis = "Z");

    /**
     * @brief Read the direction of increasing U along the surface.
     * @param uvMap Primary UV name to match, or empty for the active stream.
     * @return World-space tangent. Missing names yield zero for paths and +X for rasterization.
     * @throws std::invalid_argument For a layer name containing a null byte.
     * @code
     * auto flow = graph.UvTangent();
     * auto axis = graph.VectorMath("ABSOLUTE", flow);
     * @endcode
     */
    [[nodiscard]] ShaderLink UvTangent(std::string_view uvMap = {});

    /**
     * @brief Declare one shared Camera Data source for runtime material expressions.
     * @return Unit view vector, axial depth and distance from the camera, in socket order.
     * @details The vector points from the eye toward the hit, with positive Z pointing forward.
     * @code
     * auto [direction, depth, distance] = graph.CameraData();
     * mesh->SetMaterial(graph.Emission(graph.Multiply(depth, 0.1f)));
     * @endcode
     */
    [[nodiscard]] std::array<ShaderLink, 3> CameraData();

    /**
     * @brief Query the incoming ray at the current shading point.
     * @return Is Camera Ray. Use Output to access the other sockets on this node.
     * @details Forward camera fragments use world-space distance to the eye.
     * @code
     * auto path = graph.LightPath();
     * auto depth = graph.Output(path, "rayDepth");
     * auto glow = graph.Emission(graph.Rgb(path, depth, graph.Output(path, "isGlossyRay")));
     * @endcode
     */
    [[nodiscard]] ShaderLink LightPath();

    /**
     * @brief Control the distance response of an emitter.
     * @param strength Incident power before distance compensation. Defaults to 100.
     * @param smooth Positive squared distance at which smoothing halves the power.
     * @return Quadratic output. Select linear or constant with Output on the same link.
     * @throws std::invalid_argument For an invalid socket value.
     * @throws std::out_of_range For a removed or foreign node.
     * @details Path tracing uses the incoming segment length. Forward shading passes
     * strength through unchanged on every output.
     * @code
     * auto power = graph.LightFalloff(0.1f, 0.25f);
     * auto panel = graph.Emission({1, 0.6f, 0.2f}, graph.Output(power, "linear"));
     * @endcode
     */
    [[nodiscard]] ShaderLink LightFalloff(ShaderInput strength = 100.f, ShaderInput smooth = 0.f);

    /**
     * @brief Calculate reflection at a dielectric boundary.
     * @param ior Relative index of refraction.
     * @param normal Optional world-space normal link. Defaults to the current shading normal.
     * @return Reusable factor output in this graph.
     * @throws std::invalid_argument For an invalid socket value.
     * @throws std::out_of_range For a removed or foreign node.
     */
    [[nodiscard]] ShaderLink Fresnel(ShaderInput ior = 1.5f, const ShaderLink& normal = {});

    /**
     * @brief Weight the silhouette using the Layer Weight node.
     * @param blend Angular response control between zero and one.
     * @param normal Optional world-space normal link. Defaults to the current shading normal.
     * @return Reusable facing output in this graph.
     * @throws std::invalid_argument For an invalid socket value.
     * @throws std::out_of_range For a removed or foreign node.
     */
    [[nodiscard]] ShaderLink Facing(ShaderInput blend = 0.5f, const ShaderLink& normal = {});

    /**
     * @brief Read the reflection output of a Layer Weight node.
     * @param blend Angular response control between zero and one.
     * @param normal Optional world-space normal link. Defaults to the current shading normal.
     * @return Reusable fresnel output in this graph.
     * @throws std::invalid_argument For an invalid socket value.
     * @throws std::out_of_range For a removed or foreign node.
     */
    [[nodiscard]] ShaderLink LayerFresnel(ShaderInput blend = 0.5f, const ShaderLink& normal = {});

    /**
     * @brief Expose the primary mesh UVs as a reusable vector output.
     * @return Link owned by this graph until the producer is removed.
     */
    [[nodiscard]] ShaderLink Uv();

    /**
     * @brief Read normalized rest coordinates on a mesh or the Z-up direction in a world.
     * @return A reusable vector output. Collapsed mesh axes use the midpoint.
     */
    [[nodiscard]] ShaderLink Generated();

    /**
     * @brief Project square UVs to local directions looking down negative Z.
     * @param fov Full field of view in degrees, strictly between zero and 180.
     * @return Vector link suitable for IES and environment textures.
     * @throws std::invalid_argument For a nonfinite or invalid field of view.
     */
    [[nodiscard]] ShaderLink UvDirection(float fov = 90.f);

    /**
     * @brief Map a normalized signal onto a range with clamped endpoints.
     * @param value Scalar constant or output, typically a texture factor.
     * @param low Output for inputs at or below zero.
     * @param high Output for inputs at or above one.
     * @return Reusable scalar output.
     * @throws std::invalid_argument For an invalid socket value.
     * @throws std::out_of_range For a removed or foreign node.
     */
    [[nodiscard]] ShaderLink Remap(ShaderInput value, ShaderInput low, ShaderInput high);

    /**
     * @brief Convert a temperature signal to a scene-linear light color.
     * @param temperature Absolute temperature in kelvin, or a scalar output.
     * @return Color output which may exceed one in individual channels.
     * @throws std::invalid_argument For an invalid socket value.
     * @throws std::out_of_range For a removed or foreign node.
     */
    [[nodiscard]] ShaderLink Blackbody(ShaderInput temperature = 6500.f);

    /**
     * @brief Evaluate a monochromatic light color.
     * @param wavelength Wavelength in nanometers, or a scalar output.
     * @return Linear RGB color output.
     * @throws std::invalid_argument For an invalid socket value.
     * @throws std::out_of_range For a removed or foreign node.
     */
    [[nodiscard]] ShaderLink Wavelength(ShaderInput wavelength = 500.f);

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
    [[nodiscard]] ShaderLink Gabor(
        ShaderInput scale      = 5.f,
        ShaderInput frequency  = 2.f,
        ShaderInput anisotropy = 1.f,
        ShaderInput angle      = 0.7853981634f);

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
    [[nodiscard]] ShaderLink Gabor3D(
        ShaderLink  vector,
        glm::vec3   direction,
        ShaderInput scale      = 5.f,
        ShaderInput frequency  = 2.f,
        ShaderInput anisotropy = 1.f);

    /**
     * @brief Sample the closest site of a cellular field.
     * @param scale Number of cells per UV unit.
     * @param randomness Fraction of a cell available for site jitter.
     * @param vector Optional sample point. Empty selects the first UV set.
     * @return Distance. The same producer exposes color and position.
     * @throws std::invalid_argument For incompatible input types.
     * @throws std::out_of_range For a removed or foreign producer.
     */
    [[nodiscard]] ShaderLink
    Voronoi(ShaderInput scale = 5.f, ShaderInput randomness = 1.f, const ShaderLink& vector = {});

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
    [[nodiscard]] ShaderLink RadialTiling(
        ShaderInput       sides     = 5.f,
        ShaderInput       roundness = 0.f,
        bool              normalize = false,
        const ShaderLink& vector    = {});

    /**
     * @brief Sample fractal noise at a position or over the first UV set.
     * @param scale Frequency in UV space.
     * @param detail Additional noise octaves.
     * @param vector Optional spatial input. Empty selects the primary UVs.
     * @return Reusable value output in this graph.
     * @throws std::invalid_argument For an invalid socket value.
     * @throws std::out_of_range For a removed or foreign node.
     */
    [[nodiscard]] ShaderLink
    Noise(ShaderInput scale = 5.f, ShaderInput detail = 2.f, const ShaderLink& vector = {});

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
    [[nodiscard]] ShaderLink Noise4D(
        ShaderInput       w,
        ShaderInput       scale  = 5.f,
        ShaderInput       detail = 2.f,
        const ShaderLink& vector = {});

    /**
     * @brief Project the primary UVs or a connected position onto a gradient.
     * @param shape LINEAR, QUADRATIC, EASING, DIAGONAL, RADIAL, SPHERICAL or QUADRATIC_SPHERE.
     * @param vector Optional position. Empty selects the primary UVs.
     * @return Reusable scalar factor in the unit interval.
     * @throws std::invalid_argument For an unknown shape or incompatible input.
     * @throws std::out_of_range For a removed or foreign node.
     */
    [[nodiscard]] ShaderLink Gradient(
        std::string_view  shape  = "LINEAR",
        const ShaderLink& vector = {});

    /**
     * @brief Convert a scene-linear color to a luminance signal.
     * @param color Linear color, vector or connected signal.
     * @return Scalar output of the RGB to BW node.
     * @throws std::invalid_argument For an incompatible input.
     * @throws std::out_of_range For a removed or foreign node.
     */
    [[nodiscard]] ShaderLink Luminance(ShaderInput color);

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
    [[nodiscard]] ShaderLink
    Checker(ShaderInput a, ShaderInput b, ShaderInput scale, const ShaderLink& vector);

    /**
     * @brief Alternate two colors across the first UV set.
     * @param a First linear color.
     * @param b Second linear color.
     * @param scale Cells per UV unit.
     * @return Reusable color output in this graph.
     * @throws std::invalid_argument For an invalid socket value.
     * @throws std::out_of_range For a removed or foreign node.
     */
    [[nodiscard]] ShaderLink Checker(ShaderInput a, ShaderInput b, ShaderInput scale = 5.f);

    /**
     * @brief Interpolate two colors with a scalar weight.
     * @param a First linear color.
     * @param b Second linear color.
     * @param factor Amount of the second color.
     * @return Reusable color output in this graph.
     * @throws std::invalid_argument For an invalid socket value.
     * @throws std::out_of_range For a removed or foreign node.
     */
    [[nodiscard]] ShaderLink Mix(ShaderInput a, ShaderInput b, ShaderInput factor = 0.5f);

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
    [[nodiscard]] ShaderLink Mix(
        ShaderInput      a,
        ShaderInput      b,
        ShaderInput      factor,
        std::string_view mode,
        bool             saturate = false);

    /**
     * @brief Remap a factor to an ordered list of colors.
     * @param factor Position on the ramp.
     * @param stops At least two ordered color stops.
     * @return Reusable color output in this graph.
     * @throws std::invalid_argument For an invalid socket value.
     * @throws std::out_of_range For a removed or foreign node.
     */
    [[nodiscard]] ShaderLink Ramp(ShaderInput factor, std::initializer_list<RampStop> stops);

    /**
     * @brief Read an image using its own sampler and UV transform.
     * @param texture Shared texture source.
     * @return Reusable color output in this graph.
     * @throws std::invalid_argument For an invalid socket value.
     * @throws std::out_of_range For a removed or foreign node.
     */
    [[nodiscard]] ShaderLink ImageTexture(std::shared_ptr<const Texture> texture);

    /**
     * @brief Sample a texture at coordinates produced by another node.
     * @param texture Retained image and sampler. Explicit UVs replace the view transform.
     * @param coordinates Vector output in the current graph. X and Y select the texel.
     * @return Reusable color output. Use Output(image, "alpha") for the separate alpha.
     * @throws std::invalid_argument For an incompatible coordinate output.
     * @throws std::out_of_range For a removed or foreign node.
     */
    [[nodiscard]] ShaderLink ImageTexture(
        std::shared_ptr<const Texture> texture,
        const ShaderLink&              coordinates);

    /**
     * @brief Sample a measured light profile, returning a reusable linear intensity.
     * @param profile Immutable LM-63 data, or null for the missing-profile fallback.
     * @param direction Vector socket in the profile frame. A world can use its default ray.
     * @param strength Constant or linked multiplier of the measured intensity.
     * @return Factor socket suitable for emission or downstream arithmetic.
     * @throws std::invalid_argument For incompatible sockets or nonfinite values.
     * @throws std::out_of_range For a removed or foreign handle.
     * @code
     * auto beam = graph.IesTexture(IesProfile::Load("spot.ies"), graph.UvDirection(), 0.5f);
     * auto material = graph.Emission(beam);
     * @endcode
     */
    [[nodiscard]] ShaderLink IesTexture(
        std::shared_ptr<const IesProfile> profile,
        const ShaderLink&                 direction = {},
        ShaderInput                       strength  = 1.f);

    /**
     * @brief Replace the measured data without changing connections or previous snapshots.
     * @param node Live IES Texture handle.
     * @param profile New light profile, or null to clear the binding.
     * @throws std::invalid_argument For a different kind of node.
     * @throws std::out_of_range For an invalid node.
     */
    void SetIesProfile(ShaderNodeId node, std::shared_ptr<const IesProfile> profile);

    /**
     * @brief Create a Preetham daylight node for a background or a surface material.
     * @param sunDirection Direction to the sun in the node's Z-up frame. Normalized on publication.
     * @param turbidity Atmospheric haze, clamped to the model's range from 1 to 10.
     * @param direction Optional vector output in the same frame. Defaults to Generated().
     * @return Linear HDR color. The world maps scene axes (x, y, z) to (x, -z, y).
     * @throws std::invalid_argument For a zero sun vector, nonfinite input or incompatible link.
     * @throws std::out_of_range For a stale direction producer.
     */
    [[nodiscard]] ShaderLink SkyTexture(
        glm::vec3         sunDirection = {0.f, 0.f, 1.f},
        float             turbidity    = 2.2f,
        const ShaderLink& direction    = {});

    /**
     * @brief Sample linear panorama radiance with an optional explicit direction.
     * @param image Environment image. An empty image produces the missing-image color.
     * @param direction Vector output. Omit it to sample the incoming world direction in Background.
     * @return Reusable color socket. Set projection or interpolation on this link to change
     * filtering.
     * @throws std::invalid_argument For an incompatible direction.
     * @throws std::out_of_range For a removed or foreign link.
     */
    [[nodiscard]] ShaderLink EnvironmentTexture(
        std::shared_ptr<const Texture> image,
        const ShaderLink&              direction = {});

    /**
     * @brief Build a sky closure for MixShader, AddShader or WorldOutput.
     * @param color Linear radiance or a connected color source.
     * @param strength Radiance multiplier or a scalar expression.
     * @return Editable handle in this node pool.
     * @throws std::invalid_argument For incompatible inputs.
     * @throws std::out_of_range For a removed or foreign producer.
     */
    [[nodiscard]] ShaderNodeId BackgroundNode(
        ShaderInput color    = Color{0.8f, 0.8f, 0.8f},
        ShaderInput strength = 1.f);

    /**
     * @brief Connect a sky closure to the surface socket of a World Output.
     * @param surface Background, Emission or a composition of world closures.
     * @return Editable terminal for CompileWorld.
     * @throws std::invalid_argument For a non-shader input.
     * @throws std::out_of_range For a removed or foreign handle.
     */
    [[nodiscard]] ShaderNodeId WorldOutput(ShaderNodeId surface);

    /**
     * @brief Publish the visible sky and the incident lighting in one transaction.
     * @param root World Output or Background, zero to reuse the last successful root.
     * @param size Panorama resolution per directional field. Uniform fields use one texel.
     * @return Independent resources when Is Camera Ray affects the world, shared otherwise.
     * @throws std::invalid_argument For an invalid root, resolution or radiance.
     * @throws std::out_of_range For a removed or foreign handle.
     * @throws std::domain_error For unsupported world shading operations.
     * @code
     * const auto light = graph.BackgroundNode({1.f, 0.8f, 0.5f}, 2.f);
     * const auto sky = graph.BackgroundNode({0.2f, 0.4f, 0.8f});
     * const auto output = graph.WorldOutput(graph.MixShader(light, sky, graph.LightPath()));
     * scene.SetWorld(graph.CompileWorld(output));
     * @endcode
     */
    [[nodiscard]] WorldLighting CompileWorld(ShaderNodeId root = 0, PixelSize size = {1024, 512})
        const;

    /**
     * @brief Publish a world node for the scene sky, image-based lighting or both.
     * @param color Linear color or a graph expression, including an EnvironmentTexture.
     * @param strength Scalar radiance multiplier or a linked expression.
     * @return An immutable, prefiltered environment independent of the graph editor.
     * @throws std::invalid_argument For invalid connections or radiance.
     * @throws std::domain_error For an expression requiring a mesh or hit data.
     * @throws std::out_of_range For a removed or foreign link.
     * @code
     * auto sky = graph.Background(graph.EnvironmentTexture(texture), 1.5f);
     * scene.environment_ = scene.background_environment_ = sky;
     * @endcode
     */
    [[nodiscard]] std::shared_ptr<const Environment> Background(
        ShaderInput color,
        ShaderInput strength = 1.f);

    /**
     * @brief Return the camera field of CompileWorld, reusing the most recent unchanged world.
     * @param root Background or World Output, or zero to republish the previous world.
     * @param size Intermediate panorama dimensions. A uniform graph needs just one pixel.
     * @return A shareable environment with a separate lifetime from mesh material publications.
     * @throws std::invalid_argument For an invalid size, radiance or root type.
     * @throws std::domain_error For an expression requiring a mesh or hit data.
     * @throws std::out_of_range For a removed or foreign node.
     */
    [[nodiscard]] std::shared_ptr<const Environment> CompileEnvironment(
        ShaderNodeId root = 0,
        PixelSize    size = {1024, 512}) const;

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
    [[nodiscard]] ShaderLink
    Bump(ShaderInput height, float distance = 0.001f, float strength = 1.f, bool invert = false);

    /**
     * @brief Decode a tangent-space texture or procedural color.
     * @param color RGB output in linear data space.
     * @param strength Tangent amplitude and blend with the original normal.
     * @param directX Reverse the green channel for downward Y maps.
     * @return Normal output for Diffuse, Principled or Glass.
     * @throws std::invalid_argument For invalid parameters or incompatible signals.
     * @throws std::out_of_range For a removed or foreign node.
     */
    [[nodiscard]] ShaderLink
    NormalMap(const ShaderLink& color, float strength = 1.f, bool directX = false);

    /**
     * @brief Declare reusable emission without publishing a material.
     * @param color Linear RGB or a linked output.
     * @param strength Emission gain before layer weighting.
     * @return Graph-local surface handle for another layer or Compile.
     * @throws std::invalid_argument For a socket or type mismatch.
     * @throws std::out_of_range For foreign or removed nodes.
     */
    [[nodiscard]] ShaderNodeId EmissionNode(ShaderInput color, ShaderInput strength = 1.f);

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
    [[nodiscard]] ShaderNodeId ToonNode(
        ShaderInput       color     = Color{0.8f, 0.8f, 0.8f},
        ShaderInput       size      = 0.5f,
        ShaderInput       smooth    = 0.f,
        std::string_view  component = "DIFFUSE",
        const ShaderLink& normal    = {});

    /**
     * @brief Declare uniform absorption in the interior of a closed mesh.
     * @param color Linear RGB tint. White transmits the corresponding wavelengths.
     * @param density Optical density per world unit. Negative densities contribute zero.
     * @return Graph-local volume for SetVolume, MixShader or AddShader.
     * @throws std::invalid_argument For incompatible sockets.
     * @throws std::out_of_range For removed or foreign links.
     */
    [[nodiscard]] ShaderNodeId VolumeAbsorptionNode(
        ShaderInput color   = Color{0.8f, 0.8f, 0.8f},
        ShaderInput density = 1.f);

    /**
     * @brief Declare a reusable homogeneous scattering volume.
     * @param color Linear RGB scattering strength per channel.
     * @param density Nonnegative density per world unit.
     * @param anisotropy Mean scattering cosine. Positive values favor forward scattering.
     * @return Graph-local volume for SetVolume, MixShader or AddShader.
     * @throws std::invalid_argument For incompatible sockets.
     * @throws std::out_of_range For removed or foreign links.
     */
    [[nodiscard]] ShaderNodeId VolumeScatterNode(
        ShaderInput color      = Color{0.8f, 0.8f, 0.8f},
        ShaderInput density    = 1.f,
        ShaderInput anisotropy = 0.f);

    /**
     * @brief Declare a reusable volume with a named phase function.
     * @param color Linear RGB scattering strength.
     * @param density Nonnegative density per world unit.
     * @param phase Angular distribution and its active inputs.
     * @return Graph-local volume for Add Shader, Mix Shader or a material output.
     * @throws std::invalid_argument For incompatible sockets.
     * @throws std::out_of_range For removed or foreign links.
     */
    [[nodiscard]] ShaderNodeId
    VolumeScatterNode(ShaderInput color, ShaderInput density, ScatterPhase phase);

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
    [[nodiscard]] ShaderNodeId VolumeCoefficientsNode(
        ShaderInput  absorption = 1.f,
        ShaderInput  scatter    = 1.f,
        ShaderInput  emission   = 0.f,
        ScatterPhase phase      = ScatterPhase::HenyeyGreenstein());

    /**
     * @brief Define a medium with independent optical and emission parameters.
     * @param inputs Named values and links in this graph.
     * @return Editable volume node for composition or a direct material output.
     * @throws std::invalid_argument For an incompatible socket or invalid field name.
     * @throws std::out_of_range For removed or foreign links.
     */
    [[nodiscard]] ShaderNodeId PrincipledVolumeNode(PrincipledVolumeInputs inputs = {});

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
    [[nodiscard]] ShaderNodeId SheenNode(
        ShaderInput       color        = Color{0.8f, 0.8f, 0.8f},
        ShaderInput       roughness    = 0.5f,
        std::string_view  distribution = "MICROFIBER",
        const ShaderLink& normal       = {});

    /**
     * @brief Declare an opaque occluder that cuts a matte in the camera image.
     * @return Graph-local closure for MixShader, AddShader or Compile.
     */
    [[nodiscard]] ShaderNodeId HoldoutNode();

    /**
     * @brief Declare a clear, untinted pass-through branch.
     * @return Graph-local closure for MixShader or Compile.
     */
    [[nodiscard]] ShaderNodeId TransparentNode();

    /**
     * @brief Declare a tinted Ray Portal BSDF with world-space inputs.
     * @param color Transmission multiplier or color producer.
     * @param position Destination or link. Omit to start at the actual surface hit.
     * @param direction Outgoing vector or link. Zero keeps the incident direction.
     * @return Editable closure for MixShader, AddShader or Compile.
     * @throws std::invalid_argument For incompatible input sockets.
     * @throws std::out_of_range For removed or foreign links.
     */
    [[nodiscard]] ShaderNodeId RayPortalNode(
        ShaderInput                color     = 1.f,
        std::optional<ShaderInput> position  = std::nullopt,
        ShaderInput                direction = glm::vec3{});

    /**
     * @brief Declare a reusable Translucent BSDF for thin, light-scattering surfaces.
     * @param color Scene-linear transmittance or a linked color.
     * @param normal Optional normal or bump link. Omit it to use the mesh normal.
     * @return A graph-local surface handle for MixShader, AddShader or Compile.
     * @throws std::invalid_argument For an invalid socket or link.
     * @throws std::out_of_range For a stale or foreign node.
     */
    [[nodiscard]] ShaderNodeId TranslucentNode(ShaderInput color, const ShaderLink& normal = {});

    /**
     * @brief Declare a reusable diffuse closure.
     * @param color Linear reflectance or a linked output.
     * @param roughness Diffuse roughness in the unit interval.
     * @param normal Optional independent normal or bump signal.
     * @return Graph-local surface handle for another layer or Compile.
     * @throws std::invalid_argument For a socket or type mismatch.
     * @throws std::out_of_range For foreign or removed nodes.
     */
    [[nodiscard]] ShaderNodeId
    DiffuseNode(ShaderInput color, ShaderInput roughness = 0.f, const ShaderLink& normal = {});

    /**
     * @brief Declare a glossy reflector for reuse in shader layers.
     * @param color Scene-linear RGB or a connected signal.
     * @param roughness Perceptual GGX roughness.
     * @param normal Optional Bump or NormalMap output. An empty link keeps the mesh normal.
     * @return Graph-local handle for an independent scattering leaf.
     * @throws std::invalid_argument For an invalid socket value.
     * @throws std::out_of_range For a removed or foreign node.
     */
    [[nodiscard]] ShaderNodeId
    GlossyNode(ShaderInput color, ShaderInput roughness = 0.5f, const ShaderLink& normal = {});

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
    [[nodiscard]] ShaderNodeId MetallicNode(
        ShaderInput       color     = {0.617f, 0.577f, 0.540f},
        ShaderInput       roughness = 0.5f,
        ShaderInput       edgeTint  = {0.695f, 0.726f, 0.770f},
        const ShaderLink& normal    = {});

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
    [[nodiscard]] ShaderNodeId ConductorNode(
        ShaderInput       ior        = {2.757f, 2.513f, 2.231f},
        ShaderInput       extinction = {3.867f, 3.404f, 3.009f},
        ShaderInput       roughness  = 0.5f,
        const ShaderLink& normal     = {});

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
    [[nodiscard]] ShaderNodeId PrincipledNode(
        ShaderInput       color,
        ShaderInput       roughness = 0.5f,
        ShaderInput       metalness = 0.f,
        const ShaderLink& normal    = {});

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
    [[nodiscard]] ShaderNodeId GlassNode(
        ShaderInput       color,
        ShaderInput       roughness = 0.f,
        ShaderInput       ior       = 1.5f,
        const ShaderLink& normal    = {});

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
    [[nodiscard]] ShaderNodeId RefractionNode(
        ShaderInput       color,
        ShaderInput       roughness = 0.f,
        ShaderInput       ior       = 1.45f,
        const ShaderLink& normal    = {});

    /**
     * @brief Crossfade two closures with a clamped weight.
     * @param first Surface selected at zero.
     * @param second Surface selected at one.
     * @param factor Constant or connected blend factor.
     * @return Graph-local surface handle for another layer or Compile.
     * @throws std::invalid_argument For a socket or type mismatch.
     * @throws std::out_of_range For foreign or removed nodes.
     */
    [[nodiscard]] ShaderNodeId
    MixShader(ShaderNodeId first, ShaderNodeId second, ShaderInput factor = 0.5f);

    /**
     * @brief Sum two closure contributions without normalization.
     * @param first First surface node.
     * @param second Second surface node.
     * @return Graph-local surface handle for another layer or Compile.
     * @throws std::invalid_argument For a socket or type mismatch.
     * @throws std::out_of_range For foreign or removed nodes.
     */
    [[nodiscard]] ShaderNodeId AddShader(ShaderNodeId first, ShaderNodeId second);

    /**
     * @brief Attach a homogeneous medium and publish the material.
     * @param color Linear RGB tint or a uniform color expression.
     * @param density Absorption density in inverse world units.
     * @return Immutable medium with the current surface, or an invisible boundary without one.
     * @throws std::logic_error For invalid links or varying coefficients.
     */
    [[nodiscard]] MeshMaterial VolumeAbsorption(
        ShaderInput color   = Color{0.8f, 0.8f, 0.8f},
        ShaderInput density = 1.f);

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
    [[nodiscard]] MeshMaterial VolumeScatter(
        ShaderInput color      = Color{0.8f, 0.8f, 0.8f},
        ShaderInput density    = 1.f,
        ShaderInput anisotropy = 0.f);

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
    [[nodiscard]] MeshMaterial
    VolumeScatter(ShaderInput color, ShaderInput density, ScatterPhase phase);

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
    [[nodiscard]] MeshMaterial VolumeCoefficients(
        ShaderInput  absorption = 1.f,
        ShaderInput  scatter    = 1.f,
        ShaderInput  emission   = 0.f,
        ScatterPhase phase      = ScatterPhase::HenyeyGreenstein());

    /**
     * @brief Publish an absorbing, scattering and thermally emitting volume.
     * @param inputs Named values and links in this graph.
     * @return Immutable material for a closed mesh.
     * @throws std::invalid_argument For an incompatible socket or invalid field name.
     * @throws std::out_of_range For removed or foreign links.
     * @throws std::domain_error For unrepresentable or spatially varying coefficients.
     */
    [[nodiscard]] MeshMaterial PrincipledVolume(PrincipledVolumeInputs inputs = {});

    /**
     * @brief Create a self-illuminated material.
     * @param color Scene-linear RGB or a connected signal.
     * @param strength Radiance multiplier.
     * @return Immutable material snapshot ready for a mesh.
     * @throws std::invalid_argument For an invalid socket value.
     * @throws std::domain_error For an unsupported material expression.
     * @throws std::out_of_range For a removed or foreign node.
     */
    [[nodiscard]] MeshMaterial Emission(ShaderInput color, ShaderInput strength = 1.f);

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
    [[nodiscard]] MeshMaterial Toon(
        ShaderInput       color     = Color{0.8f, 0.8f, 0.8f},
        ShaderInput       size      = 0.5f,
        ShaderInput       smooth    = 0.f,
        std::string_view  component = "DIFFUSE",
        const ShaderLink& normal    = {});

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
    [[nodiscard]] MeshMaterial Sheen(
        ShaderInput       color        = Color{0.8f, 0.8f, 0.8f},
        ShaderInput       roughness    = 0.5f,
        std::string_view  distribution = "MICROFIBER",
        const ShaderLink& normal       = {});

    /**
     * @brief Create a camera matte that still writes depth and casts shadows.
     * @return An immutable holdout material.
     */
    [[nodiscard]] MeshMaterial Holdout();

    /**
     * @brief Let light pass through without redirection or tint.
     * @return Immutable material with zero surface coverage.
     */
    [[nodiscard]] MeshMaterial Transparent();

    /**
     * @brief Publish a portal that redirects traced rays and previews as transparency.
     * @param color Transmission multiplier or color producer.
     * @param position Destination in world space. Omit to use the surface hit.
     * @param direction Outgoing vector in world space. Zero keeps the incoming ray.
     * @return Immutable portal material.
     * @throws std::invalid_argument For incompatible input sockets.
     * @throws std::out_of_range For removed or foreign links.
     * @throws std::domain_error When a connected expression cannot be evaluated.
     */
    [[nodiscard]] MeshMaterial RayPortal(
        ShaderInput                color     = 1.f,
        std::optional<ShaderInput> position  = std::nullopt,
        ShaderInput                direction = glm::vec3{});

    /**
     * @brief Create a two-sided diffuse transmitter, such as paper lit from behind.
     * @param color Scene-linear transmittance or a linked color.
     * @param normal Optional normal or bump link. Omit it to use the mesh normal.
     * @return An immutable material snapshot with full coverage.
     * @throws std::invalid_argument For an invalid socket or link.
     * @throws std::out_of_range For a stale or foreign node.
     * @throws std::domain_error For an unsupported material expression.
     */
    [[nodiscard]] MeshMaterial Translucent(ShaderInput color, const ShaderLink& normal = {});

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
    [[nodiscard]] MeshMaterial
    Diffuse(ShaderInput color, ShaderInput roughness = 0.f, const ShaderLink& normal = {});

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
    [[nodiscard]] MeshMaterial
    Glossy(ShaderInput color, ShaderInput roughness = 0.5f, const ShaderLink& normal = {});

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
    [[nodiscard]] MeshMaterial Metallic(
        ShaderInput       color     = {0.617f, 0.577f, 0.540f},
        ShaderInput       roughness = 0.5f,
        ShaderInput       edgeTint  = {0.695f, 0.726f, 0.770f},
        const ShaderLink& normal    = {});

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
    [[nodiscard]] MeshMaterial Principled(
        ShaderInput       color,
        ShaderInput       roughness = 0.5f,
        ShaderInput       metalness = 0.f,
        const ShaderLink& normal    = {});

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
    [[nodiscard]] MeshMaterial Glass(
        ShaderInput       color,
        ShaderInput       roughness = 0.f,
        ShaderInput       ior       = 1.5f,
        const ShaderLink& normal    = {});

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
    [[nodiscard]] MeshMaterial Refraction(
        ShaderInput       color,
        ShaderInput       roughness = 0.f,
        ShaderInput       ior       = 1.45f,
        const ShaderLink& normal    = {});

    /**
     * @brief Prevent a second graph from inheriting live node identities.
     */
    ShaderGraph(const ShaderGraph&) = delete;

    /**
     * @brief Prevent reassignment across allocator lifetimes.
     */
    ShaderGraph& operator=(const ShaderGraph&) = delete;

    /**
     * @brief Inspect node types, property choices, socket identifiers and types.
     * @return UTF-8 JSON borrowed for the lifetime of the library.
     */
    [[nodiscard]] static std::string_view Catalog() noexcept;

    /**
     * @brief Find the sole material output.
     * @return Handle valid until the graph is destroyed.
     */
    [[nodiscard]] ShaderNodeId Output() const noexcept {
        return output_;
    }

    /**
     * @brief Select another socket on an expression without creating a node.
     * @param expression Any output of a live node in this graph.
     * @param socket Name of the desired output, such as color or position.
     * @return A link to the same producer with the selected output.
     * @throws std::invalid_argument For an unknown or disabled socket.
     * @throws std::out_of_range For a foreign or removed producer.
     */
    [[nodiscard]] ShaderLink Output(const ShaderLink& expression, std::string_view socket) const;

    /**
     * @brief Read a named output of a group instance or a built-in node.
     * @param node Live producer handle.
     * @param socket Output name.
     * @return Validated link in this editor.
     * @throws std::invalid_argument For an unavailable socket.
     * @throws std::out_of_range For a removed or foreign producer.
     */
    [[nodiscard]] ShaderLink Output(ShaderNodeId node, std::string_view socket) const {
        return Output(ShaderLink{node, {}}, socket);
    }

    /**
     * @brief Declare a float, color or vector input on a reusable graph.
     * @param name Stable socket name shared by all instances.
     * @param value Default used unless an instance supplies a value or a connection.
     * @return Local expression usable inside this definition.
     * @throws std::invalid_argument For a duplicate, empty name or invalid default.
     */
    [[nodiscard]] ShaderLink Parameter(std::string_view name, const ShaderValue& value);

    /**
     * @brief Declare an incoming shader for layering inside a group.
     * @param name Unique input name.
     * @return Local surface handle. An unconnected instance input contributes black.
     * @throws std::invalid_argument For an empty or duplicate input name.
     */
    [[nodiscard]] ShaderNodeId SurfaceInput(std::string_view name);

    /**
     * @brief Publish or reconnect a named result in addition to the usual SetSurface output.
     * @param name Output identifier local to this group.
     * @param source Expression forwarded by each instance.
     * @throws std::invalid_argument For an empty, unavailable or incompatible socket.
     * @throws std::out_of_range For foreign or removed producers.
     */
    void Expose(std::string_view name, const ShaderLink& source);

    /**
     * @brief Instantiate a live graph with optional per-instance values and links.
     * @param definition Shared definition edited on the same authoring thread.
     * @param bindings Overrides keyed by the definition's parameter names.
     * @return Instance handle. Compile again after editing any contributing definition.
     * @throws std::invalid_argument For missing definitions, recursive groups or bad bindings.
     * @throws std::out_of_range For foreign or removed producers.
     * @code
     * auto layer = std::make_shared<ShaderGraph>();
     * auto tint = layer->Parameter("tint", Color{1, 1, 1});
     * layer->SetSurface(layer->DiffuseNode(tint));
     * auto paint = graph.Group(layer, {{"tint", Color{1, 0, 0}}});
     * mesh.SetMaterial(graph.Compile(paint));
     * @endcode
     */
    [[nodiscard]] ShaderNodeId Group(
        std::shared_ptr<const ShaderGraph>   definition,
        std::initializer_list<ShaderBinding> bindings = {});

    /**
     * @brief Replace one definition while preserving compatible instance bindings.
     * @param node Local group instance.
     * @param definition New shared graph, kept alive until replacement or removal.
     * @throws std::invalid_argument For a cycle or a change to a connected socket domain.
     * @throws std::out_of_range For a foreign or removed instance.
     */
    void SetGroup(ShaderNodeId node, std::shared_ptr<const ShaderGraph> definition);

    /**
     * @brief Allocate a node from the graph pool.
     * @param type Case-sensitive type name from Catalog().
     * @return Handle local to this graph, valid until removal.
     * @throws std::invalid_argument For an unknown or additional output node.
     */
    [[nodiscard]] ShaderNodeId Add(std::string_view type);

    /**
     * @brief Allocate a built-in operator.
     * @param kind Operation to instantiate.
     * @return Handle valid until removal.
     * @throws std::invalid_argument For invalid operators and duplicate roots.
     */
    [[nodiscard]] ShaderNodeId Add(NodeKind kind);

    /**
     * @brief Create one node from named arguments and upstream sockets.
     * @param kind Operation to instantiate.
     * @param bindings Unique names from the operator catalog, in any order.
     * @return A live node. A rejected declaration leaves no partial connections.
     * @throws std::invalid_argument For duplicate names or incompatible arguments.
     * @throws std::out_of_range For a stale or foreign source.
     */
    [[nodiscard]] ShaderNodeId Add(NodeKind kind, std::initializer_list<ShaderBinding> bindings);

    /**
     * @brief Select the closure used to shade a mesh.
     * @param node Live surface-producing node of this graph.
     * @throws std::invalid_argument If the node has no surface output.
     * @throws std::out_of_range For a stale or foreign handle.
     */
    void SetSurface(ShaderNodeId node) {
        Connect(node, "surface", output_, "surface");
    }

    /**
     * @brief Bind a homogeneous medium independently of the surface shader.
     * @param node Volume or combination of volumes in this graph.
     * @throws std::invalid_argument For an incompatible closure.
     * @throws std::out_of_range For a stale or foreign handle.
     */
    void SetVolume(ShaderNodeId node) {
        Connect(node, ClosureLink(node).second, output_, "volume");
    }

    /**
     * @brief Remove the medium and preserve the surface connection.
     */
    void ClearVolume() {
        Disconnect(output_, "volume");
    }

    /**
     * @brief Inspect a node without bypassing socket checks.
     * @param node Live handle belonging to this graph.
     * @return Reference valid until the node is removed or the graph is destroyed.
     * @throws std::out_of_range For a stale or foreign handle.
     */
    [[nodiscard]] const ShaderNode& Get(ShaderNodeId node) const;

    /**
     * @brief Release a node and disconnect every consumer of its outputs.
     * @param node Node to remove.
     * @throws std::invalid_argument For the permanent output.
     * @throws std::out_of_range For an invalid handle.
     */
    void Remove(ShaderNodeId node);

    /**
     * @brief Set a property or socket default. A socket link takes precedence until disconnected.
     * @param node Node to edit.
     * @param input Input or property identifier from the operator catalog.
     * @param value Finite typed value in the socket's native units.
     * @throws std::invalid_argument For an invalid socket or value.
     * @throws std::out_of_range For an invalid handle.
     */
    void Set(ShaderNodeId node, std::string_view input, const ShaderValue& value);

    /**
     * @brief Edit the node producing an expression without unpacking its link.
     * @param expression Output previously returned by a helper on this graph.
     * @param input Input or property of the producer to replace.
     * @param value Typed property value or socket default.
     * @throws std::out_of_range For a removed or foreign node.
     * @throws std::invalid_argument For an unknown input or incompatible value.
     */
    void Set(const ShaderLink& expression, std::string_view input, const ShaderValue& value) {
        Set(expression.first, input, value);
    }

    /**
     * @brief Set a constant output on a value or color node.
     * @param node Source node.
     * @param output Output identifier.
     * @param value Finite typed value.
     * @throws std::invalid_argument For a computed output or incompatible value.
     * @throws std::out_of_range For an invalid handle.
     */
    void SetOutput(ShaderNodeId node, std::string_view output, const ShaderValue& value);

    /**
     * @brief Configure a node operation, mode or other catalog property.
     * @param node Node to edit.
     * @param property Property identifier, for example operation.
     * @param value Property value, for example MULTIPLY.
     * @throws std::invalid_argument For an unknown property or incompatible value.
     * @throws std::out_of_range For an invalid handle.
     */
    void SetProperty(ShaderNodeId node, std::string_view property, const ShaderValue& value);

    /**
     * @brief Bind an immutable texture or clear the binding.
     * @param node Image or environment texture node.
     * @param image Shared texture, or an empty handle to unbind.
     * @throws std::invalid_argument For a node without an image.
     * @throws std::out_of_range For an invalid handle.
     */
    void SetImage(ShaderNodeId node, std::shared_ptr<const Texture> image);

    /**
     * @brief Replace an image through the color or alpha output retained by an animation.
     * @param source Image output belonging to this graph.
     * @param image Immutable replacement texture, or an empty handle to unbind.
     * @throws std::invalid_argument For a node without an image.
     * @throws std::out_of_range For an invalid handle.
     */
    void SetImage(const ShaderLink& source, std::shared_ptr<const Texture> image) {
        SetImage(source.first, std::move(image));
    }

    /**
     * @brief Replace the points and optional handle modes of one material curve.
     * @param node Scalar, color or vector curve.
     * @param channel Scalar uses zero, RGB and XYZ use zero through two, combined RGB uses three.
     * @param points Ordered finite XY pairs copied before return. An empty span restores the line.
     * @param handles One mode per point, or an empty span for straight vector segments.
     * @throws std::invalid_argument For incompatible channels, controls or modes.
     * @throws std::out_of_range For a stale handle.
     */
    void SetCurve(
        ShaderNodeId                 node,
        unsigned                     channel,
        std::span<const glm::vec2>   points,
        std::span<const CurveHandle> handles = {});

    /**
     * @brief Replace one curve while retaining the node identity and earlier snapshots.
     * @param expression Curve output in this graph.
     * @param channel Scalar, XYZ, RGB or combined channel.
     * @param points Ordered controls or an empty span to clear the channel.
     * @param handles One handle per point or an empty span for vector handles.
     * @throws std::invalid_argument For incompatible channels, controls or modes.
     * @throws std::out_of_range For a removed or foreign node.
     */
    void SetCurve(
        const ShaderLink&            expression,
        unsigned                     channel,
        std::span<const glm::vec2>   points,
        std::span<const CurveHandle> handles = {}) {
        SetCurve(expression.first, channel, points, handles);
    }

    /**
     * @brief Move one control point without changing any handle or the extension.
     * @param node Scalar, vector or color curve.
     * @param channel Selected curve channel.
     * @param point Zero-based index in increasing input order.
     * @param position Finite XY position strictly between adjacent inputs.
     * @throws std::invalid_argument For an incompatible channel, position or input order.
     * @throws std::out_of_range For a stale node or missing point.
     */
    void SetCurvePoint(ShaderNodeId node, unsigned channel, std::size_t point, glm::vec2 position);

    /**
     * @brief Move an existing control point through the curve output.
     * @param expression Existing curve output.
     * @param channel Selected channel.
     * @param point Index of the edited knot.
     * @param position Finite XY position preserving the input order.
     * @throws std::invalid_argument For an incompatible channel, position or input order.
     * @throws std::out_of_range For a stale node or missing point.
     */
    void SetCurvePoint(
        const ShaderLink& expression,
        unsigned          channel,
        std::size_t       point,
        glm::vec2         position) {
        SetCurvePoint(expression.first, channel, point, position);
    }

    /**
     * @brief Change the tangent policy of one existing control point.
     * @param node Scalar, vector or color curve.
     * @param channel Selected curve channel.
     * @param point Zero-based index in increasing input order.
     * @param handle New mode for both sides of this point.
     * @throws std::invalid_argument For an incompatible channel or unknown mode.
     * @throws std::out_of_range For a stale node or missing point.
     */
    void SetCurveHandle(ShaderNodeId node, unsigned channel, std::size_t point, CurveHandle handle);

    /**
     * @brief Change one tangent policy through the curve output.
     * @param expression Existing curve output.
     * @param channel Selected channel.
     * @param point Index of the edited knot.
     * @param handle New tangent policy.
     * @throws std::invalid_argument For an incompatible channel or unknown mode.
     * @throws std::out_of_range For a stale node or missing point.
     */
    void SetCurveHandle(
        const ShaderLink& expression,
        unsigned          channel,
        std::size_t       point,
        CurveHandle       handle) {
        SetCurveHandle(expression.first, channel, point, handle);
    }

    /**
     * @brief Set the extension behavior shared by all channels of one curve node.
     * @param node Editable scalar, vector or color curve.
     * @param extension Endpoint policy.
     * @throws std::invalid_argument For an incompatible node or unknown extension.
     * @throws std::out_of_range For a stale node.
     */
    void SetCurveExtension(ShaderNodeId node, CurveExtension extension);

    /**
     * @brief Change all channel endpoints through the curve output.
     * @param expression Existing curve output.
     * @param extension Endpoint policy.
     * @throws std::invalid_argument For an incompatible node or unknown extension.
     * @throws std::out_of_range For a stale node.
     */
    void SetCurveExtension(const ShaderLink& expression, CurveExtension extension) {
        SetCurveExtension(expression.first, extension);
    }

    /**
     * @brief Validate a connection before replacing an existing link.
     * @param source Upstream node.
     * @param output Upstream socket identifier.
     * @param destination Consumer node.
     * @param input Consumer socket identifier.
     * @throws std::invalid_argument For cycles or incompatible or missing sockets.
     * @throws std::out_of_range For an invalid handle.
     */
    void Connect(
        ShaderNodeId     source,
        std::string_view output,
        ShaderNodeId     destination,
        std::string_view input);

    /**
     * @brief Connect a helper's output directly to a consumer socket.
     * @param source Output returned by a graph helper.
     * @param destination Consumer node.
     * @param input Input to replace.
     * @throws std::invalid_argument For cycles or incompatible or missing sockets.
     * @throws std::out_of_range For a removed or foreign node.
     */
    void Connect(const ShaderLink& source, ShaderNodeId destination, std::string_view input) {
        Connect(source.first, source.second, destination, input);
    }

    /**
     * @brief Rewire an expression without unpacking either endpoint.
     * @param source Output to read on the next publication.
     * @param destination Expression whose producer owns the input.
     * @param input Input to replace on the producer.
     * @throws std::invalid_argument For cycles or incompatible or missing sockets.
     * @throws std::out_of_range For a removed or foreign node.
     */
    void Connect(const ShaderLink& source, const ShaderLink& destination, std::string_view input) {
        Connect(source, destination.first, input);
    }

    /**
     * @brief Restore an input's authored default by dropping its incoming link.
     * @param node Consumer node.
     * @param input Input identifier.
     * @throws std::invalid_argument For an unknown socket.
     * @throws std::out_of_range For an invalid handle.
     */
    void Disconnect(ShaderNodeId node, std::string_view input);

    /**
     * @brief Restore an expression input to its stored default.
     * @param expression Output of the node to edit.
     * @param input Incoming link to drop.
     * @throws std::invalid_argument For an unknown socket.
     * @throws std::out_of_range For a removed or foreign node.
     */
    void Disconnect(const ShaderLink& expression, std::string_view input) {
        Disconnect(expression.first, input);
    }

    /**
     * @brief Freeze only reachable nodes and reuse the program until the next graph edit.
     * @details Compile on the graph editing thread. Returned materials are independent copies.
     * @return Independent material retaining immutable graph data and shared textures.
     * @throws std::invalid_argument If neither Surface nor Volume is connected.
     * @throws std::domain_error For unsupported combinations of material operators.
     */
    [[nodiscard]] MeshMaterial Compile() const;

    /**
     * @brief Select a surface or volume, including nested Mix Shader and Add Shader combinations.
     * @param root Node supplying the material closure.
     * @return Material retaining the immutable compiled program.
     * @throws std::logic_error For a stale handle or an incompatible closure.
     */
    [[nodiscard]] MeshMaterial Compile(ShaderNodeId root);

    /**
     * @brief Replace the color ramp's ordered control points atomically.
     * @param node A live color ramp.
     * @param stops Two or more finite stops in strictly increasing order, copied during this call.
     * @throws std::invalid_argument For invalid stops or a different operator.
     * @throws std::out_of_range For an invalid handle.
     */
    void SetRamp(ShaderNodeId node, std::span<const RampStop> stops);

    /**
     * @brief Select the texture size for UV-dependent expressions compiled into material maps.
     * @param size Width and height from 1 to 4096. Both default to 256.
     * @throws std::invalid_argument For an invalid texture extent.
     */
    void SetBakeSize(PixelSize size);

    /**
     * @brief Evaluate a scalar, vector or color output independently of the material root.
     * @param node Live source node of this graph.
     * @param output Numeric output name.
     * @param size Width and height from 1 to 4096.
     * @return Linear texture over the unit UV square. Spectral outputs retain RGBA16F
     * radiance. Other outputs use normalized RGBA8.
     * @throws std::invalid_argument For invalid extents or socket names.
     * @throws std::out_of_range For an invalid handle.
     * @throws std::domain_error For an unbound image or unsupported expression.
     */
    [[nodiscard]] std::shared_ptr<const Texture>
    Bake(ShaderNodeId node, std::string_view output, PixelSize size = {256, 256}) const;

private:

    /**
     * @brief Publish validated controls as a single material edit.
     * @param target Editable curve pool entry.
     * @param mapping New controls without a cached table.
     */
    void PublishCurve(ShaderNode& target, std::shared_ptr<CurveMapping> mapping);

    /**
     * @brief Bind only the selected angular sockets on a new volume closure.
     * @param kind Scattering or explicit coefficient node.
     * @param common Coefficients independent of the phase.
     * @param phase Distribution with up to two active scalar operands.
     * @return New node handle after successful validation.
     * @throws std::invalid_argument For incompatible sockets.
     * @throws std::out_of_range For removed or foreign links.
     */
    [[nodiscard]] ShaderNodeId
    AddVolumeNode(NodeKind kind, std::initializer_list<ShaderBinding> common, ScatterPhase phase);

    friend class PostGraph;
    friend class Detail::GroupBuilder;

    /**
     * @brief Allocate group metadata only for a definition or a graph with instances.
     * @return Interface and active instances owned by this editor.
     */
    Detail::GroupState& Groups();

    /**
     * @brief Synchronize published group dependencies before a cache lookup.
     * @param world Inspect environment dependencies instead of the material.
     */
    void RefreshGroups(bool world) const;

    /**
     * @brief Look up an output exposed by this definition, including the material surface.
     * @param name External socket identifier.
     * @return Producer in the definition.
     * @throws std::invalid_argument When the output has no producer.
     */
    [[nodiscard]] const ShaderLink& Export(std::string_view name) const;

    /**
     * @brief Resolve a built-in or a definition-specific socket domain.
     * @param node Live entry in this editor.
     * @param output Select an output instead of an input.
     * @param name External socket identifier.
     * @return Domain name borrowed from static metadata.
     * @throws std::invalid_argument For unknown or disconnected sockets.
     */
    [[nodiscard]] std::string_view
    SocketType(const ShaderNode& node, bool output, std::string_view name) const;

    /**
     * @brief Select the canonical output of a background or surface shader.
     * @param node Producer in the current pool.
     * @return Link for a closure input.
     * @throws std::out_of_range For a foreign or removed handle.
     */
    [[nodiscard]] ShaderLink ClosureLink(ShaderNodeId node) const;

    /**
     * @brief Validate a live connection, including links across edited group interfaces.
     * @param from Producer domain.
     * @param to Consumer domain.
     * @param consumer Type of the receiving node.
     * @return Whether the group boundary must insert a numeric conversion.
     * @throws std::invalid_argument For an unsupported conversion.
     */
    static bool
    RequireConnection(std::string_view from, std::string_view to, std::string_view consumer);

    /**
     * @brief Allocate an editor entry after checking the public operator name.
     * @param type Catalog operator or internal parameter placeholder.
     * @return Handle unique across graph editors.
     */
    ShaderNodeId Allocate(std::string_view type);

    /**
     * @brief Issue a process-wide identity for an editable or inlined node.
     * @return Nonzero handle independent of pool addresses.
     */
    static ShaderNodeId NextId() noexcept;

    /**
     * @brief Copy the active inputs of a source node for material publication.
     * @param node Local producer.
     * @return Snapshot with inactive sockets omitted.
     */
    static ShaderNode Snapshot(const ShaderNode& node);

    /**
     * @brief Look up the definition attached to an instance.
     * @param node Instance handle in this editor.
     * @return Borrowed graph retained by the instance.
     * @throws std::invalid_argument For a missing definition.
     */
    [[nodiscard]] const ShaderGraph& Definition(ShaderNodeId node) const;

    /**
     * @brief Register a named input socket for this shared graph.
     * @param name Unique interface name.
     * @param socket Output domain of the parameter placeholder.
     * @param value Optional numeric default, absent for a closure.
     * @return Local placeholder socket.
     * @throws std::invalid_argument For an empty name, a duplicate or a bad value.
     */
    ShaderLink Declare(std::string_view name, std::string_view socket, const ShaderValue* value);

    /**
     * @brief Lazily allocated definitions and dependency state, owned by the authoring thread.
     */
    std::shared_ptr<Detail::GroupState> groups_;

    /**
     * @brief Attach an optional normal to a reusable surface closure.
     * @param node Newly created surface node owned by this graph.
     * @param normal Optional normal link from this graph.
     * @return Node with a validated normal binding.
     * @throws std::invalid_argument For an incompatible output socket.
     * @throws std::out_of_range For a removed or foreign node.
     * @throws std::domain_error For an unsupported closure.
     */
    [[nodiscard]] ShaderNodeId AttachNormal(ShaderNodeId node, const ShaderLink& normal);

    /**
     * @brief Capture only the nodes that contribute to the requested output.
     * @param root Terminal node of the selected subgraph.
     * @param socket Selected output for a numeric preview or empty for a terminal node.
     * @return Immutable dense program independent of the pool.
     */
    [[nodiscard]] std::shared_ptr<Detail::CompiledGraph> Freeze(
        ShaderNodeId     root,
        std::string_view socket = {}) const;

    /**
     * @brief Default working resolution for procedural bindings.
     */
    PixelSize bake_size_{256, 256};

    /**
     * @brief Visit each upstream node once in dependency order without recursion.
     * @param roots Nodes whose dependencies should be included.
     * @param activeOnly Skip disabled texture inputs when compiling.
     * @return Ordered handles including each shared producer just once.
     */
    [[nodiscard]] std::vector<ShaderNodeId> Dependencies(
        std::span<const ShaderNodeId> roots,
        bool                          activeOnly) const;

    /**
     * @brief Keep allocator storage alive until all map elements have been destroyed.
     */
    std::shared_ptr<ShaderNodePool>                   pool_;
    std::pmr::unordered_map<ShaderNodeId, ShaderNode> nodes_;
    ShaderNodeId                                      output_{};

    /**
     * @brief Monotonic edit counter and UV maps retained across uniform-only edits.
     */
    mutable std::uint64_t     revision_{};
    mutable Detail::BakeCache bakes_;

    /**
     * @brief Last immutable program and lowered surface, never an image or a scene snapshot.
     */
    mutable std::shared_ptr<const MeshMaterial> compiled_;

    /**
     * @brief Identify the reachable nodes of the current material without a second lookup table.
     */
    mutable std::uint64_t publication_{};

    /**
     * @brief Invalidate the surface only for an edit that reaches its published output.
     * @param node Edited pool entry.
     * @param input Edited input, or empty for changes affecting all outputs.
     */
    void InvalidateSurface(const ShaderNode& node, std::string_view input = {});

    /**
     * @brief The last sky and lighting pair keyed by terminal, dependency revision and resolution.
     */
    mutable std::unique_ptr<Detail::WorldCache> world_;
};

}

#endif
