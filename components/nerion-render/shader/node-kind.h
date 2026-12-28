/**
 * @file node-kind.h
 * @brief Identify material operators independently of the renderer backend.
 */

#ifndef NXR_RENDER_SHADER_NODE_KIND_H
#define NXR_RENDER_SHADER_NODE_KIND_H

namespace XOS::Nerion {

/**
 * @brief Select the operation to allocate in a ShaderGraph.
 */
enum class NodeKind {
    /**
     * @brief Bind the root surface of a material.
     */
    OUTPUT,

    /**
     * @brief Layer diffuse, metal, glass, coat, sheen and emission.
     */
    PRINCIPLED,

    /**
     * @brief Scatter light through a rough diffuse lobe.
     */
    DIFFUSE,

    /**
     * @brief Refract and reflect light through a dielectric.
     */
    GLASS,

    /**
     * @brief Reflect light from an anisotropic conductor.
     */
    GLOSSY,

    /**
     * @brief Pass through the surface without shading.
     */
    TRANSPARENT,

    /**
     * @brief Emit radiance from a mesh.
     */
    EMISSION,

    /**
     * @brief Interpolate compatible surface lobes.
     */
    MIX_SURFACE,

    /**
     * @brief Add compatible surface lobes.
     */
    ADD_SURFACE,

    /**
     * @brief Supply a constant scene-linear color.
     */
    COLOR,

    /**
     * @brief Supply a constant scalar.
     */
    NUMBER,

    /**
     * @brief Evaluate a scalar expression.
     */
    MATH,

    /**
     * @brief Evaluate a vector expression or reduction.
     */
    VECTOR_MATH,

    /**
     * @brief Limit a scalar to an interval.
     */
    CLAMP,

    /**
     * @brief Blend two colors.
     */
    MIX_COLOR,

    /**
     * @brief Combine three scalars into one vector.
     */
    COMBINE,

    /**
     * @brief Select independent components of a vector.
     */
    SEPARATE,

    /**
     * @brief Read the primary UV set or generated rest coordinates.
     */
    COORDINATES,

    /**
     * @brief Transform a UV binding.
     */
    MAPPING,

    /**
     * @brief Sample immutable texture storage.
     */
    IMAGE,

    /**
     * @brief Interpret a tangent-space normal texture.
     */
    NORMAL_MAP,

    /**
     * @brief Repeat two alternating colors across the UV plane.
     */
    CHECKER,

    /**
     * @brief Fractal gradient noise in three dimensions.
     */
    NOISE,

    /**
     * @brief Uncorrelated values at the selected coordinate.
     */
    WHITE_NOISE,

    /**
     * @brief Distance to the nearest feature of a jittered lattice.
     */
    VORONOI,

    /**
     * @brief Periodic bands or concentric rings.
     */
    WAVE,

    /**
     * @brief Linear, radial or spherical falloff.
     */
    GRADIENT,

    /**
     * @brief Interpolate a sequence of linear color stops.
     */
    COLOR_RAMP,

    /**
     * @brief Map between two scalar intervals.
     */
    MAP_RANGE,

    /**
     * @brief Invert the linear color channels.
     */
    INVERT,

    /**
     * @brief Raise positive color components to a power.
     */
    GAMMA,

    /**
     * @brief Convert linear RGB to relative luminance.
     */
    LUMINANCE,

    /**
     * @brief Adjust the midpoint and contrast of a color.
     */
    BRIGHTNESS_CONTRAST,

    /**
     * @brief Adjust hue, saturation and value in HSV space.
     */
    HUE_SATURATION,

    /**
     * @brief Assemble a color from red, green and blue components.
     */
    COMBINE_COLOR,

    /**
     * @brief Read individual red, green and blue components.
     */
    SEPARATE_COLOR,

    /**
     * @brief Rotate a vector around a point and a normalized axis.
     */
    VECTOR_ROTATE,

    /**
     * @brief Convert a height field into a tangent normal map.
     */
    BUMP,
    /**
     * @brief Read the active texture coordinate layer.
     */
    UV_MAP,

    /**
     * @brief Build staggered rows with mortar and biased brick colors.
     */
    BRICK,

    /**
     * @brief Iteratively distort a periodic color field.
     */
    MAGIC,

    /**
     * @brief Provide an authored unit normal and its signed dot product.
     */
    NORMAL,

    /**
     * @brief Map the input to a sigmoid around the selected center.
     */
    SQUEEZE,

    /**
     * @brief Blend scalar, vector or color values with a shared factor.
     */
    MIX,
    /**
     * @brief Remap a scalar through editable control points.
     */
    FLOAT_CURVE,

    /**
     * @brief Apply combined and individual channel curves in scene-linear RGB.
     */
    COLOR_CURVE,

    /**
     * @brief Remap each vector coordinate independently.
     */
    VECTOR_CURVE,

    /**
     * @brief Compute unpolarized dielectric reflection at the shading point.
     */
    FRESNEL,

    /**
     * @brief Compute view-dependent Fresnel and facing weights.
     */
    LAYER_WEIGHT,

    /**
     * @brief Convert absolute temperature in kelvin to a linear illuminant tint.
     */
    BLACKBODY,

    /**
     * @brief Convert a monochromatic wavelength in nanometers to linear RGB.
     */
    WAVELENGTH,

    /**
     * @brief Evaluate oriented complex Gabor noise in two or three dimensions.
     */
    GABOR,

    /**
     * @brief Partition planar coordinates into oriented sectors of a rounded polygon.
     */
    RADIAL_TILING,

    /**
     * @brief Sample a latitude-longitude or mirror ball image by direction.
     */
    ENVIRONMENT_TEXTURE,

    /**
     * @brief Emit incident radiance into a world environment.
     */
    BACKGROUND,

    /**
     * @brief Read measured luminous intensity in the direction of a photometric ray.
     */
    IES_TEXTURE,

    /**
     * @brief Compensate distance attenuation along the incoming ray segment.
     */
    LIGHT_FALLOFF,

    /**
     * @brief Read the current ray class, segment length and path counters.
     */
    LIGHT_PATH,

    /**
     * @brief Transmit light diffusely through the opposite hemisphere.
     */
    TRANSLUCENT,

    /**
     * @brief Reflect from an F82-tinted or physical conductor.
     */
    METALLIC,

    /**
     * @brief Read the position of a shading point relative to the active camera.
     */
    CAMERA_DATA,

    /**
     * @brief Instantiate another graph with named input defaults and output sockets.
     */
    GROUP,

    /**
     * @brief Untinted or colored transmission through a Beckmann or GGX interface.
     */
    REFRACTION,

    /**
     * @brief Read world-space geometric attributes at the active shading point.
     */
    GEOMETRY,
    /**
     * @brief Read linear RGBA at the current mesh hit.
     */
    VERTEX_COLOR,

    /**
     * @brief Read placement, display color, pass indices and stable variation.
     */
    OBJECT_INFO,

    /**
     * @brief Convert points, directions and normals between shading spaces.
     */
    VECTOR_TRANSFORM,

    /**
     * @brief Convert a signed height into a world-space displacement vector.
     */
    DISPLACEMENT,

    /**
     * @brief Measure three signed offsets in a tangent, object or world frame.
     */
    VECTOR_DISPLACEMENT,

    /**
     * @brief Project a radial axis or read a UV tangent at the current hit.
     */
    TANGENT,

    /**
     * @brief Read a named geometry, object, instance or view-layer attribute.
     */
    ATTRIBUTE,

    /**
     * @brief End a network of world radiance closures.
     */
    OUTPUT_WORLD,

    /**
     * @brief Measure a triangle edge band in scene units or pixels.
     */
    WIREFRAME,

    /**
     * @brief Diffuse or glossy cone with an optional angular falloff.
     */
    TOON,

    /**
     * @brief Remove camera coverage while retaining opaque geometry for other rays.
     */
    HOLDOUT,

    /**
     * @brief Surface scattering by fine fibers or a velvet distribution.
     */
    SHEEN,

    /**
     * @brief Remove light along paths through a homogeneous medium.
     */
    VOLUME_ABSORPTION,

    /**
     * @brief Directional sky radiance from an analytic daylight distribution.
     */
    SKY_TEXTURE,

    /**
     * @brief Homogeneous participating medium with a selectable angular distribution.
     */
    VOLUME_SCATTER,

    /**
     * @brief Specify independent RGB absorption, scattering and emission per unit distance.
     */
    VOLUME_COEFFICIENTS,

    /**
     * @brief Control scattering, absorption tint and thermal emission in a single volume.
     */
    PRINCIPLED_VOLUME,

    /**
     * @brief Continue a light path from a new world position and direction.
     */
    RAY_PORTAL,

    /**
     * @brief Estimate local visibility over a cosine-weighted hemisphere.
     */
    AMBIENT_OCCLUSION,

    /**
     * @brief Find the closest surface along a world-space ray.
     */
    RAYCAST,

    /**
     * @brief Smooth nearby surface normals without changing geometry.
     */
    BEVEL,
};

}

#endif
