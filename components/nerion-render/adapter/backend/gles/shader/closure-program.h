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
inline constexpr auto kGlesClosureProgram = R"glsl(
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

vec4 NxrReadMap(int row, out vec2 st) {
    st = vec2(0);
    if (row == 0) return vec4(1);
    ivec4 info = ivec4(NxrRow(row));
    vec4 u = NxrRow(row+1);
    vec4 v = NxrRow(row+2);
    vec2 pair = info.y == 0 ? uv01.xy : info.y == 1 ? uv01.zw : info.y == 2 ? uv23.xy : uv23.zw;
    st = vec2(dot(u.xyz,vec3(pair,1)),dot(v.xyz,vec3(pair,1)));
    vec2 dx = dFdx(st);
    vec2 dy = dFdy(st);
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
    vec2 pixel = st * size - (filterLinear ? 0.5 : 0.0);
    ivec2 p = ivec2(floor(pixel));
    vec4 a = NxrTap(info.x,info.z,start,ivec2(size),p);
    if (!filterLinear) return a;
    vec4 b = NxrTap(info.x,info.z,start,ivec2(size),p+ivec2(1,0));
    vec4 c = NxrTap(info.x,info.z,start,ivec2(size),p+ivec2(0,1));
    vec4 d = NxrTap(info.x,info.z,start,ivec2(size),p+ivec2(1));
    vec2 t = fract(pixel);
    return mix(mix(a,b,t.x),mix(c,d,t.x),t.y);
}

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

vec3 NxrSignal(int pc, int size, vec3 n, vec3 view, float face, mat2x3 frameNormals) {
    float reg[16];
    float value = 0.0;
    for (int i=0; i<min(size,512); ++i) {
        vec4 code = NxrRow(pc+i);
        int key = int(code.x);
        float x = code.y, y = code.z, z = code.w;
        if ((key&64)!=0) x = reg[int(x)];
        if ((key&128)!=0) y = reg[int(y)];
        if ((key&256)!=0) z = reg[int(z)];
        int op = key&63;
        switch (op) {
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
        case 43: value=tanh(x); break;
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
        case 48: {
            vec2 st;
            value=NxrReadMap(int(x),st).r;
            break;
        }
        default: return vec3(0);
        }
        if ((key&512)!=0) value=clamp(value,0.0,1.0);
        reg[key>>10]=value;
    }
    return vec3(value);
}

vec3 NxrGain(int row, vec3 n, vec3 v, float face, mat2x3 frameNormals) {
    vec4 header = NxrRow(row);
    if (header.w == 0.0) return vec3(1);
    vec4 a = NxrRow(row+1);
    vec3 b = NxrRow(row+2).xyz;
    if (header.w != -0.25) return NxrViewGain(header,a,b,n,v,face);
    vec3 s = NxrSignal(row+int(header.x),int(header.y),n,v,face,frameNormals);
    return a.w==0.0 ? s : mix(a.xyz,b,a.w>0.0 ? clamp(s,0.0,1.0) : s);
}
)glsl";

}

#endif
