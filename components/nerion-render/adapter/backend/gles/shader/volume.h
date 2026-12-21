/**
 * @file volume.h
 * @brief GLES 3 scalar ray tracing with normalized grid addressing and scene depth.
 */

#ifndef NXR_RENDER_GLES_SHADER_VOLUME_H
#define NXR_RENDER_GLES_SHADER_VOLUME_H

namespace XOS::Nerion::Detail {

/**
 * @brief Project a conservative strip for each box, including cameras inside a grid.
 */
inline constexpr auto kGlesVolumeVertex = R"glsl(#version 300 es
precision highp float;
precision highp int;
layout(location=0) in mat4 placement;
layout(location=4) in mat4 toGrid;
uniform mat4 projection;
uniform vec4 raster;
flat out mat4 gridToClip;
flat out mat4 gridFromLocal;

void main() {
    mat4 box = projection * placement;
    gridToClip = box;
    gridFromLocal = toGrid;

    /*
     * Cull before expanding eye-plane straddlers. Otherwise distant boxes
     * at the side of the camera can each cover the entire viewport.
     */
    vec4 radius = abs(box[0]) + abs(box[1]) + abs(box[2]);
    vec4 center = 2.0 * box[3] + box[0] + box[1] + box[2];
    if (any(greaterThan(abs(center.xy) - radius.xy, vec2(center.w + radius.w))) ||
        center.z + radius.z < 0.0 || center.z - radius.z > center.w + radius.w ||
        center.w + radius.w <= 0.0) {
        gl_Position = vec4(2.0, 2.0, 0.0, 1.0);
        return;
    }

    vec2 corner = vec2(gl_VertexID & 1, gl_VertexID >> 1);
    vec2 position = 2.0 * corner - 1.0;
    if (center.w > radius.w) {
        vec2 lo = vec2(1.0), hi = vec2(-1.0);
        for (int i = 0; i < 8; ++i) {
            vec4 point = box * vec4(i & 1, (i >> 1) & 1, i >> 2, 1.0);
            vec2 xy = point.xy / max(point.w, 1e-20);
            lo = min(lo, xy);
            hi = max(hi, xy);
        }
        /*
         * The ray tests coverage at the pixel center. Align the dispatch
         * rectangle outwards so MSAA cannot partially mask a valid ray
         * on direct draws but cover it fully during cached resolution.
         */
        lo = floor((lo + 1.0) / raster.xy);
        hi = ceil((hi + 1.0) / raster.xy);
        position = clamp(mix(lo, hi, corner) * raster.xy - 1.0, -1.0, 1.0);
    }
    gl_Position = vec4(position, 0.0, 1.0);
}
)glsl";

/**
 * @brief Select a classification at link time and keep all editable sampling controls uniform.
 */
inline constexpr auto kGlesVolumeFragment = R"glsl(#version 300 es
precision highp float;
precision highp int;
flat in mat4 gridToClip;
flat in mat4 gridFromLocal;
uniform mat4 inverseClip;
uniform mat4 derivative;
uniform vec4 raster;
uniform vec4 shift;
uniform vec4 span;
uniform vec2 intervals;
uniform highp sampler3D field;
uniform highp sampler2D ramp;
layout(location=0) out vec4 outputColor;

/*
 * No implicit level selection inside divergent loops. The sampler
 * performs either nearest or trilinear interpolation within level zero.
 */
float sampleField(vec3 p) {
    return textureLod(field, p + shift.xyz, 0.0).r;
}

void main() {
    /*
     * The framebuffer origin is bottom-left. The inverse consumes the
     * engine's zero-to-one depth even though the strip uses GL clip space.
     */
    vec4 screen = vec4(gl_FragCoord.xy * raster.xy - 1.0, 0.0, 1.0);
    vec4 h = gridFromLocal * (inverseClip * screen);
    vec3 origin = h.xyz / h.w;
    vec3 ray = (gridFromLocal * (derivative * screen)).xyz;
    float entry = 0.0, exitTime = 1e30;
    for (int i = 0; i < 3; ++i) {
        if (ray[i] == 0.0) {
            if (origin[i] < 0.0 || origin[i] > 1.0) {
                discard;
            }
        } else {
            float a = -origin[i] / ray[i];
            float b = (1.0 - origin[i]) / ray[i];
            entry = max(entry, min(a, b));
            exitTime = min(exitTime, max(a, b));
        }
    }
    if (exitTime <= entry) {
        discard;
    }
    vec3 start = origin + ray * entry;
    vec3 segment = origin + ray * exitTime - start;
    vec3 size = vec3(textureSize(field, 0));
    int steps = int(intervals.x);
    if (steps == 0) {
        steps = int(clamp(length(segment * size) + 0.5, 1.0, 4096.0));
    }
    vec3 delta = segment / float(steps);
    float density = -3.402823e38, layer = 0.0;
    bool found = false;
    vec3 hit = start;
    for (int i = 0; i < steps; ++i) {
        vec3 p = start + delta * float(i);
        float value = sampleField(p);
#if NXR_RENDER_VOLUME_MODE == 3
        /*
         * Peak projection must visit every interval, retaining the
         * nearest position for equal maxima.
         */
        if (!found || value > density) {
            density = value;
            hit = p;
            found = true;
        }
#else
#if NXR_RENDER_VOLUME_MODE == 2
        /*
         * Sample the neighboring half step at quarter intervals to
         * detect narrow peaks before the coarse threshold crossing.
         */
        if (intervals.y > 0.0) {
            if (value <= shift.w - 0.02 * (raster.w - raster.z)) {
                continue;
            }
            for (int j = -2; j < 2; ++j) {
                hit = p + delta * (float(j) * 0.25);
                density = sampleField(hit);
                if (density > shift.w) {
                    layer = float(4 * i + j + 2);
                    found = true;
                    break;
                }
            }
            if (found) {
                break;
            }
            continue;
        }
#endif
        if (value <= shift.w) {
            continue;
        }
        hit = p;
        density = value;
        found = true;
        if (intervals.y > 0.0 && i > 0) {
            vec3 before = p - delta;
            for (int j = 0; j < 4; ++j) {
                vec3 middle = (before + hit) * 0.5;
                if (sampleField(middle) > shift.w) {
                    hit = middle;
                } else {
                    before = middle;
                }
            }
        }
        break;
#endif
    }

    /*
     * Reject misses and clip at the hit, so solid meshes can occlude
     * the interior even when they are behind the box's front face.
     */
    vec4 clip = gridToClip * vec4(hit, 1.0);
    if (!found || clip.w <= 0.0 || clip.z < 0.0 || clip.z > clip.w ||
        NxrCameraClipPosition(clip, sceneRaster.clipping, rasterMaterial.clipping)) {
        discard;
    }
    gl_FragDepth = clip.z / clip.w;
#if NXR_RENDER_VOLUME_MODE == 0 || NXR_RENDER_VOLUME_MODE == 2
    vec3 normal = vec3(0.0);
    for (int axis = 0; axis < 3; ++axis) {
        vec3 d = vec3(0.0);
#if NXR_RENDER_VOLUME_MODE == 0
        float coord = hit[axis] + shift[axis];
        if (coord < 0.0001 || coord > 0.9999) {
            normal = vec3(0.0);
            normal[axis] = coord < 0.5 ? 1.0 : -1.0;
            break;
        }
        d[axis] = 0.01;
#else
        d[axis] = 1.5 / size[axis];
#endif
        float a = sampleField(hit - d), b = sampleField(hit + d);
        normal[axis] = a - b;
        density = max(density, max(a, b));
    }
    normal /= max(length(normal), 1e-12);
#endif
#if NXR_RENDER_VOLUME_MODE == 0
    vec3 rgb = clamp(0.5 * normal + hit * 1.5 - 0.5, 0.0, 1.0);
#elif NXR_RENDER_VOLUME_MODE == 1
    vec3 rgb = clamp(hit * 2.0 - 1.0, 0.0, 1.0);
#else
    float t = clamp((density - raster.z) / (raster.w - raster.z), 0.0, 1.0);
    vec3 rgb = vec3(t);
    if (span.w > 0.0) {
        /*
         * Adjacent rays on different sampling planes cannot supply
         * one another's transfer derivative.
         */
        vec2 width = abs(vec2(dFdx(t), dFdy(t)));
        vec2 layers = vec2(dFdx(layer), dFdy(layer));
        width = mix(width, vec2(t), notEqual(layers, vec2(0.0)));
        float lod = log2(max(1.0, max(width.x, width.y) * (span.w - 1.0)));
        float u = (t * (span.w - 1.0) + 0.5) / span.w;
        rgb = textureLod(ramp, vec2(u, 0.5), lod).rgb;
    }
#if NXR_RENDER_VOLUME_MODE == 2
    rgb *= abs(dot(normal, normalize(segment * span.xyz)));
#endif
#endif
    vec4 point = vec4(gl_FragCoord.xy, gl_FragDepth, 1.0 / clip.w);
    float visibility = NxrFogVisibility(point, sceneRaster.fog, false);
    outputColor = NxrFogged(vec4(rgb, 1.0), sceneRaster.fog, visibility);
}
)glsl";

/**
 * @brief Recover the exact stored texel without filtering across field silhouettes.
 */
inline constexpr auto kGlesVolumeResolve = R"glsl(#version 300 es
precision highp float;
uniform highp sampler2D surfaceColor;
uniform highp sampler2D surfaceDepth;
layout(location=0) out vec4 outputColor;

void main() {
    ivec2 pixel = ivec2(gl_FragCoord.xy);
    vec4 color = texelFetch(surfaceColor, pixel, 0);
    if (color.a == 0.0) {
        discard;
    }
    outputColor = color;
    gl_FragDepth = texelFetch(surfaceDepth, pixel, 0).r;
}
)glsl";

}  // namespace XOS::Nerion::Detail
#endif
