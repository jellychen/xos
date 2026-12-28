/**
 * @file closure-program.h
 * @brief Execute surface expressions with the five existing GLES material samplers.
 */

#ifndef NXR_RENDER_ADAPTER_BACKEND_GLES_SHADER_CLOSURE_PROGRAM_H
#define NXR_RENDER_ADAPTER_BACKEND_GLES_SHADER_CLOSURE_PROGRAM_H

namespace XOS::Nerion::Detail {

/**
 * @brief Read the instruction page at level zero. All control records are uniform across a draw.
 */
inline constexpr auto kGlesClosureImages = R"glsl(
// Keep the selected pair in registers. The conditional sample remains
// uniform over the subinterval used by the next BSDF.
struct NxrLightChoice {
    highp vec3 albedo;
    highp vec3 irradiance;
    highp float density;
    highp float variate;
    bool refracts;
};

void NxrChooseLight(inout NxrLightChoice choice, float factor, vec3 tint, vec3 incident, bool refracts) {
    highp float power = dot(abs(tint), vec3(1.0/3.0));
    highp float part = power * factor;
    if (part < 0.00001) return;
    choice.density += part;
    highp float split = part / choice.density;
    if (choice.variate < split) {
        choice.refracts = refracts;
        choice.albedo = tint / power;
        choice.irradiance = incident;
        choice.variate /= split;
    } else {
        choice.variate = (choice.variate - split) / (1.0 - split);
    }
    choice.variate = min(0.99999994, choice.variate);
}

vec4 NxrRow(int index) {
    return texelFetch(aoMap,ivec2(index % 1024,index / 1024),0);
}

int NxrAddress(int i, int n, int mode) {
    if (mode == 0) return clamp(i,0,n-1);
    int period = mode == 1 ? n : n+n;
    int p = i - int(floor(float(i)/float(period))) * period;
    return p < n ? p : period-p-1;
}

vec4 NxrTap(int slot, int flags, ivec2 start, ivec2 size, ivec2 p) {
    ivec2 q = start + ivec2(NxrAddress(p.x,size.x,flags&3),NxrAddress(p.y,size.y,(flags>>2)&3));
    if (slot == 0) return texelFetch(baseMap,q,0);
    if (slot == 1) return texelFetch(propertyMap,q,0);
    if (slot == 2) return texelFetch(surfaceMap,q,0);
    return texelFetch(emissiveMap,q,0);
}

/*
 * Reduce long repeat runs before scaling to integer atlas coordinates.
 * Retain the sign near zero so a negative offset still taps the left seam.
 */
float NxrAtlasAxis(float s, int wrap) {
    if (isnan(s) || isinf(s)) return 0.0;
    if (wrap == 0) return clamp(s, 0.0, 1.0);
    return sign(s) * mod(abs(s), wrap == 1 ? 1.0 : 2.0);
}

/*
 * Computed coordinates bypass the mesh transform. Their zero gradients
 * select the base level even inside a nonuniform interpreter branch.
 */
vec4 NxrReadMapAt(int row, bool computed, inout vec2 st) {
    if (row == 0) return vec4(1);
    ivec4 info = ivec4(NxrRow(row));
    vec4 u = NxrRow(row+1);
    vec4 v = NxrRow(row+2);
    vec2 dx = vec2(0), dy = vec2(0);
    if (!computed) {
        vec2 pair = info.y == 0 ? uv01.xy : info.y == 1 ? uv01.zw : info.y == 2 ? uv23.xy : uv23.zw;
        st = vec2(dot(u.xyz,vec3(pair,1)),dot(v.xyz,vec3(pair,1)));
        dx = dFdx(st);
        dy = dFdy(st);
    }
    if (info.w == 0) {
        if (info.x == 0) return textureGrad(baseMap,st,dx,dy);
        if (info.x == 1) return textureGrad(propertyMap,st,dx,dy);
        if (info.x == 2) return textureGrad(surfaceMap,st,dx,dy);
        return textureGrad(emissiveMap,st,dx,dy);
    }
    ivec2 start = ivec2(NxrRow(row+3).xy);
    vec2 size = vec2(u.w,v.w);
    bool magnified = max(length(dx*size),length(dy*size)) <= 1.0;
    bool filterLinear = (info.z & (magnified ? 32 : 16)) != 0;
    vec2 source = computed ? vec2(NxrAtlasAxis(st.x, info.z & 3),
                                  NxrAtlasAxis(st.y, (info.z >> 2) & 3)) : st;
    vec2 pixel = source * size - (filterLinear ? 0.5 : 0.0);
    ivec2 p = ivec2(floor(pixel));
    vec4 a = NxrTap(info.x,info.z,start,ivec2(size),p);
    if (!filterLinear) return a;
    vec4 b = NxrTap(info.x,info.z,start,ivec2(size),p+ivec2(1,0));
    vec4 c = NxrTap(info.x,info.z,start,ivec2(size),p+ivec2(0,1));
    vec4 d = NxrTap(info.x,info.z,start,ivec2(size),p+ivec2(1));
    vec2 t = fract(pixel);
    return mix(mix(a,b,t.x),mix(c,d,t.x),t.y);
}

vec4 NxrReadMap(int row, out vec2 st) {
    st = vec2(0);
    return NxrReadMapAt(row, false, st);
}
)glsl";

/**
 * @brief Evaluate each live forward signal and preserve its shared outputs across leaves.
 */
inline constexpr auto kGlesClosureProgram = R"glsl(
// No additional varyings are needed on the ES 3.0 path.
highp vec2 edgeDX, edgeDY;
highp vec3 edgePX, edgePY;

highp float NxrEdgeWidth(float mode) {
    if (mode == 0.0) return 0.0;
    highp vec3 b = vec3(cornerWeights, 1.0 - cornerWeights.x - cornerWeights.y);
    highp vec3 dx = vec3(edgeDX, -edgeDX.x - edgeDX.y);
    highp vec3 dy = vec3(edgeDY, -edgeDY.x - edgeDY.y);
    highp vec3 metric;
    if (mode == 2.0) {
        metric = (3.0 * b) / max(sqrt(dx * dx + dy * dy), vec3(1e-30));
    } else {
        highp float rate = (length(edgePX) + length(edgePY)) / max(length(dx) + length(dy), 1e-30);
        metric = b * (rate * (1.0 - b)) * 2.0;
    }
    return min(min(metric.x, metric.y), metric.z);
}

/*
 * One private register file per fragment. A table either runs a single
 * program before shading or reuses these lanes for each independent signal.
 * The compiler keeps shared outputs live through the last leaf.
 */
highp float nxrSignalSlots[16];

/*
 * A photometric table always uses nearest, level-zero reads at texel centers.
 * Resolve the view once, then use the same integer taps on a page or a lone image.
 */
vec4 NxrIesTexel(int slot, ivec2 p) {
    if (slot == 0) return texelFetch(baseMap, p, 0);
    if (slot == 1) return texelFetch(propertyMap, p, 0);
    if (slot == 2) return texelFetch(surfaceMap, p, 0);
    return texelFetch(emissiveMap, p, 0);
}

float NxrIesDistribution(int row, vec2 angles) {
    int slot = int(NxrRow(row).x);
    ivec2 origin = ivec2(NxrRow(row + 3).xy);
    ivec2 size = ivec2(NxrRow(row + 1).w, NxrRow(row + 2).w);
    ivec2 count = ivec2(max(0, size.x - 4), size.y / 2);
    ivec2 cell = ivec2(0);
    vec2 t = vec2(0);
    /*
     * The first row and column store split-precision interval endpoints.
     * On an interior knot choose the interval to its left. Axial profiles
     * have no horizontal intervals and need only the polar search.
     */
    for (int axis = count.x == 0 ? 1 : 0; axis < 2; ++axis) {
        int first = 0, end = count[axis];
        float angle = angles[axis];
        while (first < end) {
            int mid = (first + end) >> 1;
            ivec2 p = axis == 0 ? ivec2(mid + 1, 0) : ivec2(0, mid + 1);
            vec4 record = NxrIesTexel(slot, origin + p);
            vec2 bounds = record.rb + record.ga * (1.0 / 4096.0);
            if (angle > bounds.y && mid + 1 < end) {
                first = mid + 1;
            } else if (mid > first && angle <= bounds.x) {
                end = mid;
            } else {
                cell[axis] = mid;
                t[axis] = bounds.y > bounds.x
                    ? clamp((angle - bounds.x) / (bounds.y - bounds.x), 0.0, 1.0) : 0.0;
                break;
            }
        }
    }
    /*
     * Each column contains the high and residual halves of a polar cubic.
     * Only non-axial profiles need the four-column azimuth interpolation.
     */
    ivec2 start = origin + ivec2(cell.x + 1, 2 * cell.y + 1);
    vec4 taps = vec4(0);
    int columns = count.x == 0 ? 1 : 4;
    for (int i = 0; i < columns; ++i) {
        ivec2 top = start + ivec2(i, 0);
        vec4 c = NxrIesTexel(slot, top) + NxrIesTexel(slot, top + ivec2(0, 1)) * (1.0 / 4096.0);
        taps[i] = c.r + t.y * (c.g + t.y * (c.b + t.y * c.a));
    }
    float result = taps.x;
    if (columns == 4) {
        float slope = 0.5 * (taps.z - taps.x);
        float delta = taps.z - taps.y;
        float bend = (0.5 * (taps.w - taps.y) + slope) - 2.0 * delta;
        float inner = (t.x - 1.0) * bend + (delta - slope);
        result = taps.y + t.x * (slope + t.x * inner);
    }
    return max(result, 0.0) * (1.0 / 2048.0);
}

vec3 NxrSignal(int pc, int size, vec3 n, vec3 view, float face, mat2x3 frameNormals) {
    int previousView = -1;
    bool previousComputed = false;
    vec2 previousUv = vec2(0);
    vec4 sampled = vec4(0.0);

    /*
     * Keep the staged vectors separate from the sixteen scalar lanes.
     * Only the raycast instruction touches the depth sampler or hit cache.
     */
    vec3 rayOrigin = vec3(0), rayDirection = vec3(0);
    vec2 rayKey = vec2(0);
    vec4 rayResult = vec4(0, 0, 0, -1);
    bool rayChanged = true, raySelf = false;
    float value = 0.0;
    for (int i=0; i<min(size,512); ++i) {
        vec4 code = NxrRow(pc+i);
        int key = int(code.x);
        float x = code.y, y = code.z, z = code.w;
        if ((key&64)!=0) x = nxrSignalSlots[int(x)];
        if ((key&128)!=0) y = nxrSignalSlots[int(y)];
        if ((key&256)!=0) z = nxrSignalSlots[int(z)];
        int op = key&63;
        switch (op) {
        case 0: value = NxrOctahedron(vec3(x, y, z)); break;
        case 63: value = NxrScreenVisibility(int(x), y, int(z), frameNormals); break;
        case 1: case 2: case 3: value=x; break;
        case 4: value=x+y; break;
        case 5: value=x-y; break;
        case 6: value=x*y; break;
        case 7: value=y==0.0 ? 0.0 : x/y; break;
        case 8: value=min(x,y); break;
        case 9: value=max(x,y); break;
        case 10: value=abs(x); break;
        case 11: value=sqrt(max(x,0.0)); break;
        case 12: value=float(x<y); break;
        case 13: value=float(x>y); break;
        case 14: value = NxrAngularResponse(x,abs(dot(view,n)),face); break;
        case 51: value = NxrAngularResponse(x,y,face); break;
        case 52: {
            /*
             * The saturation bit marks an XYZ staging record. Both records
             * borrow ordinary operands but must not overwrite scalar inputs.
             */
            if ((key & 512) != 0) {
                vec3 staged = vec3(x, y, z);
                if ((key >> 10) == 0) {
                    rayChanged = rayChanged || any(notEqual(rayOrigin, staged));
                    rayOrigin = staged;
                } else {
                    rayChanged = rayChanged || any(notEqual(rayDirection, staged));
                    rayDirection = staged;
                }
                continue;
            }

            /*
             * Descriptor rows are positive, so the sign distinguishes local
             * queries. All six scalar sockets can share one traversal.
             */
            int channel = int(z) & 7;
            bool localRay = (int(z) & 8) != 0;
            vec2 request = vec2(localRay ? -x : x, y);
            if (rayChanged || any(notEqual(rayKey, request))) {
                rayResult = NxrScreenRaycast(int(x), rayOrigin, rayDirection, y, localRay,
                                             frameNormals, raySelf);
                rayKey = request;
                rayChanged = false;
            }
            bool hit = rayResult.w >= 0.0;
            if (channel == 0) value = float(hit);
            else if (channel == 1) value = float(raySelf);
            else if (channel == 2) value = hit ? rayResult.w : y;
            else value = channel < 6 ? rayResult[channel - 3] : 0.0;
            break;
        }
        case 15: value=x*y+z; break;
        case 16: value=y==0.0 ? 1.0 : x==0.0 || (x<0.0 && y!=trunc(y)) ? 0.0 :
            pow(abs(x),y) * (x<0.0 && mod(y,2.0)!=0.0 ? -1.0 : 1.0); break;
        case 17: value=x>0.0 && y>0.0 && y!=1.0 ? log(x)/log(y) : 0.0; break;
        case 18: value=x>0.0 ? inversesqrt(x) : 0.0; break;
        case 19: value=exp(x); break;
        case 20: value=sign(x); break;
        case 21: value=float(x==y || abs(x-y)<=max(z,1.1920929e-7)); break;
        case 22: case 23: {
            float d=z-abs(x-y);
            float k=d>0.0 ? d*(d/z)*(d/z)/6.0 : 0.0;
            value=op==22 ? min(x,y)-k : max(x,y)+k;
            break;
        }
        case 24: value=floor(x+0.5); break;
        case 25: value=floor(x); break;
        case 26: value=ceil(x); break;
        case 27: value=trunc(x); break;
        case 28: value=fract(x); break;
        case 29: value=y==0.0 ? 0.0 : x-y*trunc(x/y); break;
        case 30: value=y==0.0 ? 0.0 : mod(x,y); break;
        case 31: value=y==z ? z : mod(x-z,y-z)+z; break;
        case 32: value=y==0.0 ? 0.0 : floor(x/y)*y; break;
        case 33: value=y==0.0 ? 0.0 : abs(fract((x-y)/(2.0*y))*2.0*y-y); break;
        case 34: value=sin(x); break;
        case 35: value=cos(x); break;
        case 36: value=tan(x); break;
        case 37: value=asin(clamp(x,-1.0,1.0)); break;
        case 38: value=acos(clamp(x,-1.0,1.0)); break;
        case 39: value=atan(x); break;
        case 40: value=x==0.0 && y==0.0 ? 0.0 : atan(x,y); break;
        case 41: value=sinh(x); break;
        case 42: value=cosh(x); break;
        case 43: value=tanh(clamp(x, -10.0, 10.0)); break;
        case 44: value=radians(x); break;
        case 45: value=degrees(x); break;
        case 46: return vec3(x,y,z);
        case 47: value=x==8.0 ? length(lighting.camera.xyz-worldPosition) : float(x==0.0); break;
        case 50: {
            int axis = int(x) % 3;
            if (x < 3.0) value = worldPosition[axis];
            else if (x < 6.0) value = frameNormals[0][axis];
            else if (x < 9.0) value = frameNormals[1][axis];
            else if (x < 12.0) value = view[axis];
            else if (x == 12.0) value = float(face < 0.0);
            else if (x < 15.0) value = cornerWeights[int(x)-13];
            else if (x == 15.0) value = NxrEdgeWidth(y);
            else if (x < 19.0) {
                highp vec3 n0 = frameNormals[0];
                highp vec3 side = cross(generatedAxis,n0);
                value = cross(n0,NxrUnit(side))[int(x)-16];
            } else if (x < 21.0) value = x == 19.0 ? 0.5 : 0.0;
            else if (x == 31.0) value = hashPosition[int(y)];
            else if (x == 30.0) value = worldTangent.w;
            else if (x >= 27.0) value = graphTangent[int(x) - 27];
            else if (x >= 25.0) value = uv01[int(x) - 25];
            else {
                highp float slot = material[22].w;
                value = float(x == 24.0);
                if (slot >= 2.0 && (y == 0.0 || y + 2.0 == slot)) {
                    value = layerColor[int(x) - 21];
                }
            }
            break;
        }
        case 49: {
            highp vec3 p = (lighting.worldToView * vec4(worldPosition, 1.0)).xyz;
            p.z = -p.z;
            highp float d = length(p);
            value = x < 3.0 ? p[min(int(x),2)] / max(d,1e-30) : (x == 3.0 ? abs(p.z) : d);
            break;
        }
        case 48: case 58: case 59: case 60: case 61: case 62: {
            /*
             * The tagged red read consumes angles. Leave the ordinary UV
             * and RGBA cache intact for subsequent scalar and fused reads.
             */
            if (op == 58 && (key & 512) != 0) {
                value = NxrIesDistribution(int(x), vec2(y, z));
                break;
            }
            /*
             * Only implicit reads share a coordinate per view. Explicit
             * reads must also match both coordinates before reusing RGBA.
             */
            bool computed = op != 48;
            vec2 st = vec2(y, z);

            /*
             * Cache the actual curve lookup coordinates. Neighboring
             * channels may reuse the same interior RGBA sample.
             */
            bool curve = op == 59 && (key & 512) != 0;
            if (curve) {
                if (y >= 0.0 && y <= 1.0) {
                    st = vec2((256.0 * y + 0.5) / 257.0, 0.25);
                } else {
                    st = vec2((2.0 * z + (y < 0.0 ? 0.5 : 1.5)) / 257.0, 0.75);
                }
            }
            if (int(x) != previousView || computed != previousComputed ||
                (computed && any(notEqual(st, previousUv)))) {
                sampled = NxrReadMapAt(int(x), computed, st);
                previousView = int(x);
                previousComputed = computed;
                previousUv = st;
            }

            /*
             * Both UV operands have been read, so the destination may
             * reclaim their lanes. Store the original HDR and alpha values.
             */
            if (curve) {
                float delta = y - clamp(y, 0.0, 1.0);
                value = delta == 0.0 ? sampled[int(z)]
                    : sampled.x + delta * ((sampled.y + sampled.z / 2048.0) * exp2(sampled.w));
                nxrSignalSlots[key >> 10] = value;
                continue;
            }
            if (op == 62) {
                int dst = key >> 10;
                nxrSignalSlots[dst] = sampled.r;
                nxrSignalSlots[dst + 1] = sampled.g;
                nxrSignalSlots[dst + 2] = sampled.b;
                nxrSignalSlots[dst + 3] = sampled.a;
                continue;
            }
            value = sampled[computed ? op - 58 : int(y)];
            break;
        }
        case 53: value = y == 0.0 ? 1.0 : (x > 0.0 ? pow(x, y) : x); break;
        case 54: {
            /*
             * Keep hue in sectors until the graph applies its rotation.
             * Achromatic inputs have no hue and must not divide by zero.
             */
            highp float peak = max(x, max(y, z));
            highp float span = peak - min(x, min(y, z));
            if (span == 0.0) {
                value = 0.0;
            } else if (peak == x) {
                value = (y - z) / span;
            } else if (peak == y) {
                value = 2.0 + (z - x) / span;
            } else {
                value = 4.0 + (x - y) / span;
            }
            break;
        }
        case 55: value = clamp(abs(x - 3.0) - 1.0, 0.0, 1.0) * y + z; break;
        case 56: value = clamp(2.0 - abs(x - 2.0), 0.0, 1.0) * y + z; break;
        case 57: value = clamp(2.0 - abs(x - 4.0), 0.0, 1.0) * y + z; break;
        default: return vec3(0);
        }
        if ((key&512)!=0) value=clamp(value,0.0,1.0);
        nxrSignalSlots[key>>10]=value;
    }
    return vec3(value);
}

/*
 * One call site for the texture-backed interpreter keeps the driver from
 * cloning every opcode per socket. Registers from the shared prefix stay
 * live across leaves. Independent tables reuse them one program at a time.
 */
float NxrApplyLeaf(vec4 prefix, vec4 link, int offset, bool portal, vec3 view,
                   float face, mat2x3 frameNormals, inout vec3 normal, inout vec3 base,
                   inout vec3 emission, inout vec2 properties) {
    float weight = link.x;
    int first = prefix.z > 0.0 ? 0 : (link.z != 0.0 ? 1 : 2);
    int end = offset < 0 ? 2 : (portal ? 3 : 7);

    /*
     * Run the shared prefix and leaf weight against the original frame.
     * Four three-row headers select tint, emission, roughness and metallic.
     * A portal only reads tint. A linked normal follows all twelve rows.
     */
    for (int stage = first; stage < end; ++stage) {
        bool gain = stage >= 2 && stage < 6;
        int row = offset + 3 * (stage - 2);
        int pc = 0;
        int count = 0;
        vec3 value = vec3(0.0);
        bool interpolate = false;
        if (stage == 0) {
            pc = int(prefix.y);
            count = int(prefix.z);
        } else if (stage == 1) {
            if (link.z <= 0.0) {
                if (link.z == -1.0) {
                    weight = nxrSignalSlots[int(link.y)];
                }
                continue;
            }
            pc = int(link.y);
            count = int(link.z);
        } else if (stage == 6) {
            count = int(NxrRow(offset + 2).w);
            if (count == 0) {
                continue;
            }
            pc = offset + 12;
        } else {
            vec4 header = NxrRow(row);
            if (header.w == 0.0) {
                continue;
            }
            if (header.w == -0.375) {
                ivec3 ids = ivec3(header.xyz);
                value = vec3(nxrSignalSlots[ids.x], nxrSignalSlots[ids.y], nxrSignalSlots[ids.z]);
                interpolate = true;
            } else if (header.w == -0.25) {
                pc = row + int(header.x);
                count = int(header.y);
                interpolate = true;
            } else {
                value = NxrViewGain(header, NxrRow(row + 1), NxrRow(row + 2).xyz, normal, view, face);
            }
        }
        if (count > 0) {
            value = NxrSignal(pc, count, gain ? normal : frameNormals[0], view, face, frameNormals);
        }
        if (interpolate) {
            vec4 low = NxrRow(row + 1);
            if (low.w != 0.0) {
                value = mix(low.xyz, NxrRow(row + 2).xyz, low.w > 0.0 ? clamp(value, 0.0, 1.0) : value);
            }
        }
        switch (stage) {
        case 1: weight = value.x; break;
        case 2: base *= value; break;
        case 3: emission = value; break;
        case 4: properties.x *= value.x; break;
        case 5: properties.y *= value.x; break;
        case 6: {
            float squared = dot(value, value);
            if (squared > 0.0 && !isinf(squared) &&
                dot(value, frameNormals[1]) > 0.0 && dot(value, view) > 0.0) {
                normal = value * inversesqrt(squared);
            }
            break;
        }
        }
    }
    return weight;
}
)glsl";

}

#endif
