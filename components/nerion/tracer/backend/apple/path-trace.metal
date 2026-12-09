// Included after the Metal triangle intersector selected by the host.
#ifndef NXR_PATH_TRANSMISSION
#define NXR_PATH_TRANSMISSION 1
#endif
#ifndef NXR_PATH_ENVIRONMENT
#define NXR_PATH_ENVIRONMENT 1
#endif
#ifndef NXR_PATH_SKY
#define NXR_PATH_SKY 1
#endif
#ifndef NXR_PATH_RECT_LIGHT
#define NXR_PATH_RECT_LIGHT 1
#endif

#if NXR_TRACE_NATIVE
#define PATH_ACCELERATION primitive_acceleration_structure acceleration
#define PATH_ACCELERATION_ARGS acceleration
#define PATH_QUERY(ray) QueryHardwareClosest(ray, acceleration)
#else
#define PATH_ACCELERATION const device TraceNode* nodes, const device TracePrimitive* primitives, uint nodeCount
#define PATH_ACCELERATION_ARGS nodes, primitives, nodeCount
#define PATH_QUERY(ray) QueryClosest(ray, nodeCount, nodes, primitives)
#endif

constant float kPathPi = 3.14159265358979323846f;
constant float kPathInfinity = INFINITY;
constant uint kPathMiss = 0xffffffffu;

struct PathVertex {
    float4 normal;
    float4 color;
};

struct PathFace {
    uint4 verticesAndMaterial;
    uint4 geometricBits;
};

struct PathMaterial {
    float4 colorRoughness;
    float4 specularMetalness;
    float4 coverageFlagsModel;
    float4 transmissionIorThin;
    float4 absorption;
};

struct PathLight {
    float4 position;
    float4 energy;
    float4 cone;
    float4 decay;
};

struct PathView {
    float4 eyeNear;
    float4 forwardFar;
    float4 rightOrtho;
    float4 up;
    float4 bounds;
    float4 background;
    float4 ambient;
    float4 gradient[3];
    float4 curvature[5];
    float4 environment;
    float4 sky;
};

struct PathDispatch {
    uint4 frame;
    uint4 tile;
    uint4 sampling;
};

struct PathSurface {
    float3 position;
    float3 normal;
    float3 geometric;
    float3 color;
    float3 specular;
    float roughness;
    float metalness;
    uint model;
    float3 absorption;
    float transmission;
    float ior;
    bool thinWalled;
    bool front;
};

struct PathScatter {
    float3 direction;
    float3 weight;
    bool delta;
};

uint PathPermute(uint value) {
    uint mixed = ((value >> ((value >> 28u) + 4u)) ^ value) * 277803737u;
    return (mixed >> 22u) ^ mixed;
}

float PathRandom(thread uint& state) {
    state = state * 747796405u + 2891336453u;
    return float(PathPermute(state) >> 8u) * 0x1p-24f;
}

TraceRay PathCameraRay(constant PathView& view, uint2 dimensions, uint pixel, thread uint& rng) {
    float x = (float(pixel % dimensions.x) + PathRandom(rng)) / float(dimensions.x);
    float y = (float(pixel / dimensions.x) + PathRandom(rng)) / float(dimensions.y);
    float3 offset = view.rightOrtho.xyz * mix(view.bounds.x, view.bounds.y, x) +
                    view.up.xyz * mix(view.bounds.w, view.bounds.z, y);
    if (view.rightOrtho.w != 0) {
        return {float4(view.eyeNear.xyz + offset, view.eyeNear.w), view.forwardFar};
    }
    float3 direction = normalize(view.forwardFar.xyz * view.eyeNear.w + offset);
    float cosine = dot(direction, view.forwardFar.xyz);
    return {float4(view.eyeNear.xyz, view.eyeNear.w / cosine),
            float4(direction, view.forwardFar.w / cosine)};
}

TraceRay PathSpawnRay(PathSurface surface, float3 direction, float limit) {
    float3 magnitudes = abs(surface.position);
    float bias = max(1e-6f, max(magnitudes.x, max(magnitudes.y, magnitudes.z)) * (6 * 0x1p-23f));
    float sign = dot(surface.geometric, direction) < 0 ? -1.0f : 1.0f;
    return {float4(surface.position + sign * bias * surface.geometric, 0),
            float4(direction, limit - bias)};
}

float3 PathBarycentric(TraceHit hit) {
    return float3(1 - hit.u - hit.v, hit.u, hit.v);
}

float4 PathVertexColor(const device PathVertex* vertices, uint3 indices, float3 weights) {
    return vertices[indices.x].color * weights.x + vertices[indices.y].color * weights.y +
           vertices[indices.z].color * weights.z;
}

TraceHit PathIntersect(
    TraceRay ray,
    const device PathVertex* vertices,
    const device PathFace* faces,
    const device PathMaterial* materials,
    thread uint& rng,
    PATH_ACCELERATION) {
    while (ray.origin.w < ray.direction.w) {
        TraceHit hit = PATH_QUERY(ray);
        if (hit.primitiveIndex == kPathMiss) {
            return hit;
        }
        PathFace face = faces[hit.primitiveIndex];
        PathMaterial material = materials[face.verticesAndMaterial.w];
        uint flags = uint(material.coverageFlagsModel.z);
        uint side = flags & 3u;
        bool front = dot(ray.direction.xyz, as_type<float4>(face.geometricBits).xyz) < 0;
        if ((side != 0 || front) && (side != 1 || !front)) {
            float cutoff = material.coverageFlagsModel.x;
            bool blend = (flags & 8u) != 0;
            if (!blend && cutoff <= 0) {
                return hit;
            }
            float alpha = material.coverageFlagsModel.y *
                          PathVertexColor(vertices, face.verticesAndMaterial.xyz, PathBarycentric(hit)).a;
            if (alpha >= cutoff &&
                (!blend || alpha >= 1 || (alpha > 0 && PathRandom(rng) < alpha))) {
                return hit;
            }
        }
        // Distances are nonnegative. Advance by one representable step for older Metal compilers.
        uint nearBits = as_type<uint>(max(ray.origin.w, hit.distance)) & 0x7fffffffu;
        ray.origin.w = as_type<float>(nearBits + 1u);
    }
    return {ray.direction.w, 0, 0, kPathMiss};
}

PathSurface PathReadSurface(
    TraceRay ray,
    TraceHit hit,
    const device PathVertex* vertices,
    const device PathFace* faces,
    const device PathMaterial* materials) {
    PathFace face = faces[hit.primitiveIndex];
    PathMaterial material = materials[face.verticesAndMaterial.w];
    uint3 indices = face.verticesAndMaterial.xyz;
    float3 weights = PathBarycentric(hit);
    float3 geometric = as_type<float4>(face.geometricBits).xyz;
    bool front = dot(ray.direction.xyz, geometric) < 0;
    geometric = front ? geometric : -geometric;
    float3 normal = geometric;
    if ((uint(material.coverageFlagsModel.z) & 4u) == 0) {
        float3 interpolated = vertices[indices.x].normal.xyz * weights.x +
                              vertices[indices.y].normal.xyz * weights.y +
                              vertices[indices.z].normal.xyz * weights.z;
        float norm2 = dot(interpolated, interpolated);
        if (norm2 > 0 && isfinite(norm2)) {
            float3 candidate = (front ? interpolated : -interpolated) * rsqrt(norm2);
            if (dot(candidate, geometric) > 0 && dot(candidate, ray.direction.xyz) < 0) {
                normal = candidate;
            }
        }
    }
    return {
        ray.origin.xyz + hit.distance * ray.direction.xyz,
        normal,
        geometric,
        max(material.colorRoughness.xyz * PathVertexColor(vertices, indices, weights).xyz, 0.0f),
        material.specularMetalness.xyz,
        material.colorRoughness.w,
        material.specularMetalness.w,
        uint(material.coverageFlagsModel.w),
        material.absorption.xyz,
        material.transmissionIorThin.x,
        material.transmissionIorThin.y,
        material.transmissionIorThin.z != 0,
        front
    };
}

float PathDiffuseProbability(PathSurface surface) {
    if (surface.model != 2) {
        return 1;
    }
    float3 luminance = float3(0.2126f, 0.7152f, 0.0722f);
    float diffuse = dot((1 - surface.metalness) * surface.color, luminance);
    float gloss = 2 * dot(mix(surface.specular, surface.color, surface.metalness), luminance);
    return diffuse + gloss > 0 ? diffuse / (diffuse + gloss) : 1.0f;
}

float3 PathGgx(float roughness, float nv, float nl, float nh) {
    float alpha = roughness * roughness;
    float alpha2 = alpha * alpha;
    float denominator = (1 - nh * nh) + nh * nh * alpha2;
    float distribution = alpha2 / (kPathPi * denominator * denominator);
    float viewMask = sqrt(nv * nv * (1 - alpha2) + alpha2);
    float lightMask = sqrt(nl * nl * (1 - alpha2) + alpha2);
    float visibility = 0.5f / (nl * viewMask + nv * lightMask);
    return float3(distribution, visibility, distribution / (2 * (nv + viewMask)));
}

float3 PathEvaluateReflection(PathSurface surface, float3 view, float3 light, thread float& pdf) {
    pdf = 0;
    float nv = dot(surface.normal, view);
    float nl = dot(surface.normal, light);
    if (nv <= 0 || nl <= 0 || dot(surface.geometric, light) <= 0) {
        return float3(0);
    }
    float diffusePdf = nl / kPathPi;
    if (surface.model != 2) {
        pdf = diffusePdf;
        return surface.color * diffusePdf;
    }
    float3 halfVector = normalize(view + light);
    float nh = clamp(dot(surface.normal, halfVector), 0.0f, 1.0f);
    float vh = clamp(dot(view, halfVector), 0.0f, 1.0f);
    float grazing = 1 - vh;
    float grazing2 = grazing * grazing;
    float3 f0 = mix(surface.specular, surface.color, surface.metalness);
    float3 fresnel = f0 + (1 - f0) * (grazing2 * grazing2 * grazing);
    float3 terms = PathGgx(surface.roughness, nv, nl, nh);
    float probability = PathDiffuseProbability(surface);
    pdf = probability * diffusePdf + (1 - probability) * terms.z;
    float3 diffuse = (1 - surface.metalness) * (1 - fresnel) * surface.color / kPathPi;
    return (diffuse + fresnel * terms.x * terms.y) * nl;
}

float3 PathVisibleMicrofacet(
    PathSurface surface, float3 view, float3 tangent, float3 bitangent, float2 disk) {
    float3 n = surface.normal;
    float alpha = surface.roughness * surface.roughness;
    float3 stretched = normalize(
        float3(alpha * dot(view, tangent), alpha * dot(view, bitangent), dot(view, n)));
    float radial2 = dot(stretched.xy, stretched.xy);
    float3 first = radial2 > 0
        ? float3(-stretched.y, stretched.x, 0) * rsqrt(radial2)
        : float3(1, 0, 0);
    float3 second = cross(stretched, first);
    disk.y = mix(sqrt(max(0.0f, 1 - disk.x * disk.x)), disk.y, 0.5f * (1 + stretched.z));
    float3 projected = disk.x * first + disk.y * second +
                       sqrt(max(0.0f, 1 - dot(disk, disk))) * stretched;
    float3 microfacet = normalize(float3(alpha * projected.xy, max(0.0f, projected.z)));
    return tangent * microfacet.x + bitangent * microfacet.y + n * microfacet.z;
}

float3 PathSampleReflection(PathSurface surface, float3 view, thread uint& rng) {
    float selector = PathRandom(rng);
    float azimuth = 2 * kPathPi * PathRandom(rng);
    float elevation = PathRandom(rng);
    float2 disk = float2(cos(azimuth), sin(azimuth)) * sqrt(elevation);
    float3 n = surface.normal;
    float3 axis = abs(n.z) < 0.99f ? float3(0, 0, 1) : float3(1, 0, 0);
    float3 tangent = normalize(cross(axis, n));
    float3 bitangent = cross(n, tangent);
    if (selector < PathDiffuseProbability(surface)) {
        return tangent * disk.x + bitangent * disk.y + n * sqrt(1 - elevation);
    }
    return reflect(-view, PathVisibleMicrofacet(surface, view, tangent, bitangent, disk));
}

float PathRelativeIor(PathSurface surface) {
    return surface.front || surface.thinWalled ? surface.ior : 1 / surface.ior;
}

bool PathRoughDielectric(PathSurface surface) {
    return surface.ior > 1 && surface.roughness > 0.015f;
}

float PathFresnel(float cosine, float eta, bool thinWalled) {
    cosine = clamp(cosine, 0.0f, 1.0f);
    float sin2 = (1 - cosine * cosine) / (eta * eta);
    if (sin2 >= 1) {
        return 1;
    }
    float transmitted = sqrt(1 - sin2);
    float s = (cosine - eta * transmitted) / (cosine + eta * transmitted);
    float p = (eta * cosine - transmitted) / (eta * cosine + transmitted);
    float value = 0.5f * (s * s + p * p);
    return thinWalled ? 2 * value / (1 + value) : value;
}

float3 PathDielectricTint(PathSurface surface) {
    return surface.thinWalled || !surface.front ? surface.color : float3(1);
}

float3 PathEvaluateDielectric(
    PathSurface surface, float3 view, float3 outgoing, thread float& pdf) {
    pdf = 0;
    float3 normal = surface.normal;
    float nv = dot(normal, view);
    float nl = dot(normal, outgoing);
    if (nv <= 0 || nl * dot(surface.geometric, outgoing) <= 0) {
        return float3(0);
    }
    float eta = PathRelativeIor(surface);
    bool reflected = nl > 0;
    float3 visible = reflected ? outgoing : reflect(outgoing, normal);
    bool refracted = !reflected && !surface.thinWalled;
    float3 sum = refracted ? view + eta * outgoing : view + visible;
    float norm2 = dot(sum, sum);
    if (!(norm2 > 0)) {
        return float3(0);
    }
    float3 halfVector = (dot(sum, normal) < 0 ? -sum : sum) / sqrt(norm2);
    float vh = dot(view, halfVector);
    float lh = dot(refracted ? outgoing : visible, halfVector);
    if (vh <= 0 || (refracted ? lh >= 0 : lh <= 0)) {
        return float3(0);
    }
    float cosine = abs(nl);
    float nh = clamp(dot(normal, halfVector), 0.0f, 1.0f);
    float3 terms = PathGgx(surface.roughness, nv, cosine, nh);
    float fresnel = PathFresnel(vh, eta, surface.thinWalled);
    float response = terms.x * terms.y * cosine;
    if (reflected) {
        pdf = fresnel * terms.z;
        return float3(fresnel * response);
    }
    if (fresnel == 1) {
        return float3(0);
    }
    float conversion = 1;
    float radianceScale = 1;
    if (refracted) {
        float denominator = lh + vh / eta;
        conversion = 4 * vh * (-lh / max(denominator * denominator, 1e-20f));
        radianceScale = 1 / (eta * eta);
    }
    pdf = (1 - fresnel) * terms.z * conversion;
    return (1 - fresnel) * PathDielectricTint(surface) * (response * conversion * radianceScale);
}

float3 PathEvaluate(PathSurface surface, float3 view, float3 outgoing, thread float& pdf) {
    if (NXR_PATH_TRANSMISSION == 0 || surface.transmission == 0) {
        return PathEvaluateReflection(surface, view, outgoing, pdf);
    }
    pdf = 0;
    float3 response = float3(0);
    if (surface.transmission < 1) {
        response = PathEvaluateReflection(surface, view, outgoing, pdf) * (1 - surface.transmission);
        pdf *= 1 - surface.transmission;
    }
    if (PathRoughDielectric(surface)) {
        float dielectricPdf;
        response += PathEvaluateDielectric(surface, view, outgoing, dielectricPdf) * surface.transmission;
        pdf += dielectricPdf * surface.transmission;
    }
    return response;
}

PathScatter PathSampleDielectric(PathSurface surface, float3 view, thread uint& rng) {
    float selector = PathRandom(rng);
    float azimuth = 2 * kPathPi * PathRandom(rng);
    float elevation = PathRandom(rng);
    float eta = PathRelativeIor(surface);
    if (eta == 1) {
        return {-view, PathDielectricTint(surface), true};
    }
    bool rough = PathRoughDielectric(surface);
    float3 normal = surface.normal;
    float3 halfVector = normal;
    if (rough) {
        float3 axis = abs(normal.z) < 0.99f ? float3(0, 0, 1) : float3(1, 0, 0);
        float3 tangent = normalize(cross(axis, normal));
        halfVector = PathVisibleMicrofacet(
            surface, view, tangent, cross(normal, tangent),
            float2(cos(azimuth), sin(azimuth)) * sqrt(elevation));
    }
    float cosine = dot(view, halfVector);
    if (!(cosine > 0)) {
        return {float3(0), float3(0), false};
    }
    bool reflected = selector < PathFresnel(cosine, eta, surface.thinWalled);
    float3 outgoing = reflect(-view, halfVector);
    if (!reflected) {
        outgoing = surface.thinWalled ? reflect(outgoing, normal) : refract(-view, halfVector, 1 / eta);
    }
    float sign = reflected ? 1.0f : -1.0f;
    if (!(sign * dot(normal, outgoing) > 0 && sign * dot(surface.geometric, outgoing) > 0)) {
        return {float3(0), float3(0), false};
    }
    float ratio = surface.thinWalled ? 1.0f : eta;
    float3 weight = reflected ? float3(1) : PathDielectricTint(surface) / (ratio * ratio);
    return {outgoing, weight, !rough};
}

float3 PathTransmittance(float3 absorption, float distance) {
    if (!any(absorption > 0)) {
        return float3(1);
    }
    return isfinite(distance) ? exp(-absorption * distance) : select(float3(0), float3(1), absorption == 0);
}

bool PathCrossesVolume(PathSurface surface, float3 direction) {
    return NXR_PATH_TRANSMISSION != 0 && surface.transmission > 0 && !surface.thinWalled &&
           dot(surface.geometric, direction) < 0;
}

float3 PathAmbient(constant PathView& view, float3 normal) {
    float3 light = view.ambient.xyz;
    if (view.ambient.w >= 1) {
        for (uint index = 0; index < 3; ++index) {
            light += view.gradient[index].xyz * normal[index];
        }
    }
    if (view.ambient.w >= 2) {
        float x = normal.x, y = normal.y, z = normal.z;
        light += view.curvature[0].xyz * (x * y) + view.curvature[1].xyz * (y * z) +
                 view.curvature[2].xyz * (z * z) + view.curvature[3].xyz * (x * z) +
                 view.curvature[4].xyz * (x * x - y * y);
    }
    return max(light, 0.0f);
}

float3 PathDirect(
    PathSurface surface,
    float3 view,
    PathLight light,
    float3 absorption,
    thread TraceRay& shadow, thread uint& rng) {
    bool rectangle = NXR_PATH_RECT_LIGHT != 0 && light.decay.y != 0;
    float3 direction = light.position.xyz;
    float distance = kPathInfinity;
    float3 energy = light.energy.xyz;
    if (rectangle || light.position.w >= 0) {
        float3 point = direction;
        float3 halfWidth = float3(0), halfHeight = float3(0);
        if (rectangle) {
            halfWidth = float3(light.position.w, light.energy.w, light.cone.w);
            halfHeight = light.cone.xyz;
            float u = PathRandom(rng) * 2 - 1;
            float v = PathRandom(rng) * 2 - 1;
            point += u * halfWidth + v * halfHeight;
        }
        float3 offset = point - surface.position;
        distance = length(offset);
        if (!(distance > 1e-6f && isfinite(distance))) {
            return float3(0);
        }
        direction = offset / distance;
        if (rectangle) {
            float projected = dot(direction, cross(halfWidth, halfHeight));
            if (!(projected > 0)) {
                return float3(0);
            }
            energy *= 4 * projected / (distance * distance);
        } else {
            if (light.position.w > 0) {
                if (distance >= light.position.w) {
                    return float3(0);
                }
                float radius = distance / light.position.w;
                float squared = radius * radius;
                float edge = 1 - squared * squared;
                energy *= edge * edge;
            }
            if (light.cone.w > 0) {
                float angle = dot(-direction, light.cone.xyz);
                if (!(angle >= light.cone.w)) {
                    return float3(0);
                }
                if (light.energy.w > light.cone.w) {
                    energy *= smoothstep(light.cone.w, light.energy.w, angle);
                }
            }
            float decay = max(0.0f, light.decay.x);
            float falloff = decay == 2 ? distance * distance : pow(distance, decay);
            energy /= max(0.01f, falloff);
        }
    }
    float pdf;
    float3 response;
    if (surface.model == 3 && !rectangle) {
        float coordinate = clamp(0.5f + 0.5f * dot(surface.normal, direction), 0.0f, 1.0f);
        response = surface.color * ((0.7f + 0.3f * smoothstep(
            0.7f - 1e-6f, 0.7f + 1e-6f, coordinate)) / kPathPi);
    } else {
        response = PathEvaluate(surface, view, direction, pdf);
    }
    float3 medium = PathCrossesVolume(surface, direction)
        ? (surface.front ? surface.absorption : float3(0)) : absorption;
    float3 value = response * energy * PathTransmittance(medium, distance);
    if (any(value != float3(0))) {
        shadow = PathSpawnRay(surface, direction, distance);
    }
    return value;
}

float3 PathAtlasTexel(texture2d<float, access::read> atlas, int2 coordinate, bool rgbm) {
    int2 extent = int2(atlas.get_width(), atlas.get_height());
    float4 value = atlas.read(uint2(clamp(coordinate, int2(0), extent - 1)));
    return rgbm ? value.rgb * (16.0f * value.a) : value.rgb;
}

float3 PathAtlasBand(
    texture2d<float, access::read> atlas, uint face, float2 uv, int base, int level, bool rgbm) {
    int extent = max(base >> level, 1);
    int stride = extent + 2;
    int left = level < 2 ? 0 : 3 * (base / 2 + 2);
    int top = level == 0 ? 0 : 2 * (base + 2);
    if (level > 1) {
        top += 2 * (base / 2 - 2 * extent + 2 * (level - 2));
    }
    float2 point = float2(left + int(face % 3u) * stride, top + int(face / 3u) * stride) +
                   0.5f + uv * float(extent);
    int2 lower = int2(floor(point));
    float2 fraction = point - float2(lower);
    return mix(
        mix(PathAtlasTexel(atlas, lower, rgbm), PathAtlasTexel(atlas, lower + int2(1, 0), rgbm), fraction.x),
        mix(PathAtlasTexel(atlas, lower + int2(0, 1), rgbm),
            PathAtlasTexel(atlas, lower + int2(1, 1), rgbm), fraction.x),
        fraction.y);
}

float3 PathRadiance(
    texture2d<float, access::read> atlas, float4 metadata, float3 direction, float blur) {
    bool rgbm = metadata.w == 2;
    int base = int(atlas.get_width()) / 3 - 2;
    if (base <= 0) {
        return PathAtlasTexel(atlas, int2(0), rgbm) * metadata.z;
    }
    float3 ray = float3(
        metadata.x * direction.x + metadata.y * direction.z,
        direction.y,
        metadata.x * direction.z - metadata.y * direction.x);
    float3 absolute = abs(ray);
    float2 uv;
    uint face;
    if (absolute.x >= absolute.y && absolute.x >= absolute.z) {
        face = ray.x >= 0 ? 0u : 1u;
        uv = float2(ray.x >= 0 ? -ray.z : ray.z, -ray.y) * (0.5f / absolute.x) + 0.5f;
    } else if (absolute.y >= absolute.z) {
        face = ray.y >= 0 ? 2u : 3u;
        uv = float2(ray.x, ray.y >= 0 ? ray.z : -ray.z) * (0.5f / absolute.y) + 0.5f;
    } else {
        face = ray.z >= 0 ? 4u : 5u;
        uv = float2(ray.z >= 0 ? ray.x : -ray.x, -ray.y) * (0.5f / absolute.z) + 0.5f;
    }
    int last = int(atlas.get_height()) == 2 * (base + 2) ? 0 : max(0, 28 - int(clz(uint(base))));
    float lod = clamp(blur, 0.0f, 1.0f) * float(last);
    int level = int(lod);
    float3 low = PathAtlasBand(atlas, face, uv, base, level, rgbm);
    float fraction = lod - float(level);
    return (fraction > 0 ? mix(low, PathAtlasBand(atlas, face, uv, base, level + 1, rgbm), fraction)
                         : low) * metadata.z;
}

float PathEnvironmentPdf(const device float* cdf, float3 direction, bool uniformEnvironment) {
    if (uniformEnvironment) {
        return 1 / (4 * kPathPi);
    }
    float azimuth = atan2(direction.z, direction.x);
    float phi = azimuth < 0 ? azimuth + 2 * kPathPi : azimuth;
    uint column = uint(clamp(int(phi * (256 / (2 * kPathPi))), 0, 255));
    uint row = uint(clamp(int((direction.y + 1) * 64), 0, 127));
    uint index = 256 * row + column;
    float previous = index == 0 ? 0.0f : cdf[index - 1];
    return ((cdf[index] - previous) / cdf[32767]) * (32768 / (4 * kPathPi));
}

float3 PathSampleEnvironment(const device float* cdf, thread uint& rng, bool uniformEnvironment) {
    if (uniformEnvironment) {
        PathRandom(rng);
        float phi = 2 * kPathPi * PathRandom(rng);
        float y = 2 * PathRandom(rng) - 1;
        float radius = sqrt(max(0.0f, 1 - y * y));
        return float3(radius * cos(phi), y, radius * sin(phi));
    }
    float total = cdf[32767];
    float belowTotal = as_type<float>(as_type<uint>(total) - 1u);
    float selector = min(PathRandom(rng) * total, belowTotal);
    uint first = 0, last = 32768;
    while (first < last) {
        uint mid = first + (last - first) / 2;
        if (cdf[mid] <= selector) {
            first = mid + 1;
        } else {
            last = mid;
        }
    }
    float phi = (float(first % 256u) + PathRandom(rng)) * (2 * kPathPi / 256);
    float y = 2 * (float(first / 256u) + PathRandom(rng)) / 128 - 1;
    float radius = sqrt(max(0.0f, 1 - y * y));
    return float3(radius * cos(phi), y, radius * sin(phi));
}

float PathMisWeight(float sampled, float alternative) {
    if (!(alternative > 0)) {
        return 1;
    }
    float ratio = alternative / sampled;
    return 1 / (1 + ratio * ratio);
}

float4 IntegrateMetalPath(
    TraceRay ray,
    uint maxBounces,
    uint lightCount,
    constant PathView& view,
    const device PathVertex* vertices,
    const device PathFace* faces,
    const device PathMaterial* materials,
    const device PathLight* lights,
    const device float* environmentCdf,
    texture2d<float, access::read> environment,
    texture2d<float, access::read> sky,
    float primaryLightSample,
    thread uint& rng,
    PATH_ACCELERATION) {
    float3 radiance = float3(0);
    float3 throughput = float3(1);
    float3 absorption = float3(0);
    float etaScale = 1;
    float coverage = 0;
    float scatteringPdf = 0;
    bool hasEnvironment = NXR_PATH_ENVIRONMENT != 0;
    bool uniformEnvironment = hasEnvironment && environment.get_width() == 1 && environment.get_height() == 1;
    uint previousEnvironmentChoices = 0;
    for (uint bounce = 0; bounce <= maxBounces; ++bounce) {
        TraceHit hit = PathIntersect(ray, vertices, faces, materials, rng, PATH_ACCELERATION_ARGS);
        if (hit.primitiveIndex == kPathMiss) {
            if (bounce == 0) {
                if (NXR_PATH_SKY != 0) {
                    return float4(PathRadiance(sky, view.sky, ray.direction.xyz, view.up.w), 1);
                }
                return float4(view.background.xyz * view.background.w, view.background.w);
            }
            if (hasEnvironment) {
                float weight = scatteringPdf > 0 && previousEnvironmentChoices > 0
                    ? PathMisWeight(scatteringPdf, PathEnvironmentPdf(environmentCdf, ray.direction.xyz, uniformEnvironment) / float(previousEnvironmentChoices))
                    : 1.0f;
                radiance += throughput * PathTransmittance(absorption, ray.direction.w) *
                            PathRadiance(environment, view.environment, ray.direction.xyz, 0.0f) * weight;
            }
            break;
        }
        coverage = 1;
        throughput *= PathTransmittance(absorption, hit.distance);
        PathSurface surface = PathReadSurface(ray, hit, vertices, faces, materials);
        if (surface.model == 0) {
            radiance += throughput * surface.color;
            break;
        }
        bool sampleEnvironment = hasEnvironment &&
            !(uniformEnvironment && surface.model == 1 && bounce < maxBounces);
        uint lightChoices = lightCount + uint(sampleEnvironment);
        previousEnvironmentChoices = sampleEnvironment ? lightChoices : 0;
        float3 viewDirection = -ray.direction.xyz;
        radiance += throughput * surface.color * PathAmbient(view, surface.normal) *
                    ((1 - surface.metalness) * (1 - surface.transmission) / kPathPi);
        TraceRay shadow{};
        float3 direct = float3(0);
        if (lightChoices > 0) {
            float random = PathRandom(rng);
            float selector = bounce == 0 ? primaryLightSample : random;
            uint light = min(uint(selector * float(lightChoices)), lightChoices - 1);
            if (light < lightCount) {
                direct = throughput * PathDirect(surface, viewDirection, lights[light], absorption, shadow, rng) *
                         float(lightChoices);
            } else {
                float3 direction = PathSampleEnvironment(environmentCdf, rng, uniformEnvironment);
                float pdf = PathEnvironmentPdf(environmentCdf, direction, uniformEnvironment);
                if (pdf > 0) {
                    float brdfPdf;
                    float3 response = PathEvaluate(surface, viewDirection, direction, brdfPdf);
                    float weight = bounce < maxBounces
                        ? PathMisWeight(pdf / float(lightChoices), brdfPdf) : 1.0f;
                    float3 medium = PathCrossesVolume(surface, direction)
                        ? (surface.front ? surface.absorption : float3(0)) : absorption;
                    direct = throughput * response * PathTransmittance(medium, kPathInfinity) *
                             PathRadiance(environment, view.environment, direction, 0.0f) *
                             (weight * float(lightChoices) / pdf);
                    shadow = PathSpawnRay(surface, direction, kPathInfinity);
                }
            }
        }
        bool active = bounce < maxBounces;
        if (active) {
            bool dielectric = NXR_PATH_TRANSMISSION != 0 && surface.transmission > 0 &&
                              PathRandom(rng) < surface.transmission;
            PathScatter scatter = dielectric
                ? PathSampleDielectric(surface, viewDirection, rng)
                : PathScatter{PathSampleReflection(surface, viewDirection, rng), float3(1), false};
            float3 next = scatter.direction;
            active = dot(next, next) > 0;
            scatteringPdf = 0;
            if (active && scatter.delta) {
                throughput *= scatter.weight;
            } else if (active) {
                float pdf;
                float3 response = PathEvaluate(surface, viewDirection, next, pdf);
                active = pdf > 0;
                if (active) {
                    throughput *= response / pdf;
                    scatteringPdf = pdf;
                }
            }
            if (active && dielectric && PathCrossesVolume(surface, next)) {
                absorption = surface.front ? surface.absorption : float3(0);
                float ior2 = surface.ior * surface.ior;
                etaScale *= surface.front ? ior2 : 1 / ior2;
            }
            if (active) {
                float peak = max(throughput.x, max(throughput.y, throughput.z));
                active = peak > 0 && isfinite(peak);
                if (active && bounce >= 3) {
                    float survive = clamp(peak * etaScale, 0.05f, 0.95f);
                    active = PathRandom(rng) < survive;
                    throughput /= survive;
                }
                ray = PathSpawnRay(surface, normalize(next), kPathInfinity);
            }
        }
        if (any(direct != float3(0)) &&
            PathIntersect(shadow, vertices, faces, materials, rng, PATH_ACCELERATION_ARGS)
                .primitiveIndex == kPathMiss) {
            radiance += direct;
        }
        if (!active) {
            break;
        }
    }
    return float4(radiance, coverage);
}

kernel void IntegratePaths(
    device float4* output [[buffer(0)]],
    constant PathView& view [[buffer(1)]],
#if NXR_TRACE_NATIVE
    primitive_acceleration_structure acceleration [[buffer(2)]],
#else
    const device TraceNode* nodes [[buffer(2)]],
    const device TracePrimitive* primitives [[buffer(3)]],
#endif
    constant PathDispatch& dispatch [[buffer(4)]],
    const device PathVertex* vertices [[buffer(5)]],
    const device PathFace* faces [[buffer(6)]],
    const device PathMaterial* materials [[buffer(7)]],
    const device PathLight* lights [[buffer(8)]],
    const device float* environmentCdf [[buffer(9)]],
    texture2d<float, access::read> environment [[texture(0)]],
    texture2d<float, access::read> sky [[texture(1)]],
    uint index [[thread_position_in_grid]]) {
    if (index >= dispatch.tile.z) {
        return;
    }
#if !NXR_TRACE_NATIVE
    uint nodeCount = dispatch.tile.w;
#endif
    uint pixel = dispatch.tile.x + index % dispatch.tile.y +
                 (index / dispatch.tile.y) * dispatch.frame.x;
    float4 sum = dispatch.sampling.w != 0 ? float4(0) : output[index];
    uint pixelSeed = dispatch.frame.z ^ (pixel * 0x9e3779b9u);
    uint lightOffset = PathPermute(pixelSeed ^ 0xa511e9b3u);
    for (uint sampleIndex = 0; sampleIndex < dispatch.sampling.y; ++sampleIndex) {
        uint sample = dispatch.sampling.x + sampleIndex;
        uint rng = pixelSeed ^ (sample * 0x85ebca6bu);
        float primaryLightSample = float((lightOffset ^ reverse_bits(sample)) >> 8u) * 0x1p-24f;
        TraceRay ray = PathCameraRay(view, dispatch.frame.xy, pixel, rng);
        sum += IntegrateMetalPath(
            ray, dispatch.frame.w, dispatch.sampling.z, view, vertices, faces,
            materials, lights, environmentCdf, environment, sky, primaryLightSample, rng,
            PATH_ACCELERATION_ARGS);
    }
    output[index] = sum;
}
