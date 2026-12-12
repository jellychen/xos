/**
 * @file spirv-test.cc
 * @brief Exercises every execution model, deterministic output and failure atomicity.
 */

#include "performance-test.h"
#include "source-test.h"
#include "semantic-test.h"
#include "../../components/glsl/compiler/compiler.h"
#include "../../components/glsl/compiler/program/codegen/emitter/spir-v/spirv-emitter.h"

#include "../../components/glsl/compiler/program/codegen/emitter/spir-v/types.h"

#include <chrono>
#include <cmath>
#include <limits>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <memory_resource>
#include <span>

namespace {

using Stage   = GLSL::IrShaderStage;
using Emitter = XOS::Glsl::SpirvEmitter;
using Words   = std::vector<std::uint32_t>;

/**
 * @brief Pairs a complete shader body with independent binary expectations.
 */
struct Shader {
    /**
     * @brief Source stage and expected SPIR-V execution model.
     */
    Stage         stage_;
    std::uint32_t model_;

    /**
     * @brief Instruction that must survive lowering of this example.
     */
    std::uint32_t opcode_;

    /**
     * @brief GLSL source following the common version and extension preamble.
     */
    std::string_view source_;

    /**
     * @brief Optional stable name for the straight-line numeric oracle.
     */
    std::string_view numeric_{};
};

/**
 * @brief The first entries follow the frontend stage order. Extra cases exercise shared lowering.
 */
constexpr Shader kShaders[] = {
    {Stage::EShLangVertex, 0, 148, R"(
layout(location=0) in vec3 position;
layout(location=1) in vec3 normal;
layout(location=0) out vec3 color;
vec3 shade(vec3 direction) {
    float light = max(dot(normalize(direction), vec3(0.0, 1.0, 0.0)), 0.0);
    return mix(vec3(0.15, 0.2, 0.3), vec3(0.9, 0.72, 0.45), light);
}
void main() {
    color = shade(normal);
    gl_Position = vec4(position, 1.0);
}
)"},
    {Stage::EShLangTessControl, 1, 224, R"(
layout(vertices=3) out;
void main() {
    gl_out[gl_InvocationID].gl_Position = gl_in[gl_InvocationID].gl_Position;
    if (gl_InvocationID == 0) gl_TessLevelOuter[0] = 1.0;
    barrier();
}
)"},
    {Stage::EShLangTessEvaluation, 2, 62, R"(
layout(triangles, equal_spacing, ccw) in;
void main() { gl_Position = vec4(gl_TessCoord, 1.0); }
)"},
    {Stage::EShLangGeometry, 3, 218, R"(
layout(points) in;
layout(points, max_vertices=1) out;
void main() {
    gl_Position = gl_in[0].gl_Position;
    EmitVertex();
    EndPrimitive();
}
)"},
    {Stage::EShLangFragment, 4, 87, R"(
layout(location=0) in vec2 uv;
layout(binding=0) uniform sampler2D tex;
layout(location=0) out vec4 color;
void main() {
    color = texture(tex, uv);
    if (color.a < 0.5) discard;
}
)"},
    {Stage::EShLangCompute, 5, 128, R"(
layout(local_size_x=4, local_size_y=2) in;
layout(std430, set=0, binding=1) buffer Buf { uint data[]; } buf;
void main() {
    uint i = gl_GlobalInvocationID.y * 4u + gl_GlobalInvocationID.x;
    buf.data[i] += 1u;
}
)"},
    {Stage::EShLangRayGen, 5313, 4445, R"(
layout(binding=0) uniform accelerationStructureEXT scene;
layout(location=0) rayPayloadEXT vec3 payload;
void main() {
    traceRayEXT(scene, 0u, 255u, 0u, 0u, 0u, vec3(gl_LaunchIDEXT), 0.0,
                vec3(0.0, 0.0, 1.0), 100.0, 0);
}
)"},
    {Stage::EShLangIntersect, 5314, 5334, R"(
hitAttributeEXT vec2 hit;
void main() { hit = vec2(0.5); reportIntersectionEXT(1.0, 1u); }
)"},
    {Stage::EShLangAnyHit, 5315, 4448, "void main() { ignoreIntersectionEXT; }"},
    {Stage::EShLangClosestHit, 5316, 80, R"(
layout(location=0) rayPayloadInEXT vec3 payload;
hitAttributeEXT vec2 hit;
void main() { payload = vec3(hit, gl_HitTEXT); }
)"},
    {Stage::EShLangMiss, 5317, 62, R"(
layout(location=0) rayPayloadInEXT vec3 payload;
void main() { payload = gl_WorldRayDirectionEXT; }
)"},
    {Stage::EShLangCallable, 5318, 133, R"(
layout(location=0) callableDataInEXT vec3 data;
void main() { data *= 2.0; }
)"},
    {Stage::EShLangTask, 5364, 5294, R"(
layout(local_size_x=1) in;
void main() { EmitMeshTasksEXT(1u, 1u, 1u); }
)"},
    {Stage::EShLangMesh, 5365, 5295, R"(
layout(local_size_x=1) in;
layout(points, max_vertices=1, max_primitives=1) out;
void main() {
    SetMeshOutputsEXT(1u, 1u);
    gl_MeshVerticesEXT[0].gl_Position = vec4(0.0, 0.0, 0.0, 1.0);
    gl_PrimitivePointIndicesEXT[0] = 0u;
}
)"},
    {Stage::EShLangFragment, 4, 245, R"(
layout(location=0) out vec4 color;
void main() {
    float x = 1.0;
    for (int i = 0; i < 3; ++i) x += float(i);
    if (x > 1.0 && ++x < 8.0) x *= 2.0;
    color = vec4(x >= 3.0 ? x : 1.0);
}
)"},
    {Stage::EShLangVertex, 0, 145, R"(
layout(set=0, binding=0) uniform Frame { mat4 mvp; vec4 color; } frame;
layout(location=0) in vec3 p;
void main() { gl_Position = frame.mvp * vec4(p, 1.0); }
)"},
    {Stage::EShLangVertex, 0, 79, R"(
layout(location=0) in vec4 bounds;
void main() {
    vec2 corner = vec2(gl_VertexIndex & 1, gl_VertexIndex >> 1);
    gl_Position = vec4(bounds.xy + corner * bounds.zw, 0.0, 1.0);
}
)"},
    {Stage::EShLangFragment, 4, 133, R"(
layout(location=0) in vec4 fill;
layout(location=0) out vec4 color;
void main() { color = vec4(fill.rgb * fill.a, fill.a); }
)"},
    {Stage::EShLangVertex, 0, 57, R"(
float scale(float x);
void main() { gl_Position = vec4(scale(1.0)); }
float scale(float x) { return x * 2.0; }
)"},
    {Stage::EShLangVertex, 0, 81, R"(
struct Vertex { vec3 p; float w; };
void main() {
    Vertex v = Vertex(vec3(0.0), 1.0);
    gl_Position = vec4(v.p, v.w);
}
)"},
    {Stage::EShLangFragment, 4, 79, R"(
layout(location=0) out vec4 color;
void main() {
    vec2 a[2] = vec2[](vec2(0.0), vec2(1.0));
    color.xy = a[1];
    color.zw = a[0];
    color.yx += vec2(0.5);
}
)"},
    {Stage::EShLangFragment, 4, 251, R"(
layout(location=0) out vec4 color;
void main() {
    switch (int(gl_FragCoord.x)) {
    case 1: color = vec4(0.0); break;
    default: color = vec4(1.0);
    }
}
)"},
    {Stage::EShLangFragment, 4, 87, R"(
layout(binding=0) uniform sampler2D tex;
layout(location=0) out vec4 color;
void main(){ ivec2 uv=ivec2(gl_FragCoord.xy); color=texture(tex,uv); }
)"},
    {Stage::EShLangFragment, 4, 252, R"(
layout(location=0) in vec3 color;
layout(location=0) out vec4 result;
void main(){
    if(gl_FragCoord.x < 8.0) discard;
    result=vec4(color.bgr,1.0);
}
)"},
    {Stage::EShLangCompute, 5, 62, R"(
layout(local_size_x=1) in;
layout(std430,binding=0) buffer Output { uint values[]; };
void main(){values[gl_GlobalInvocationID.x]=7u;}
)"},
    {Stage::EShLangCompute, 5, 99, R"(
layout(local_size_x=1) in;
layout(binding=0,rgba32f) readonly uniform image2D src;
layout(binding=1,rgba32f) writeonly uniform image2D dst;
void main(){ivec2 p=ivec2(gl_GlobalInvocationID.xy);imageStore(dst,p,imageLoad(src,p));}
)"},
    {Stage::EShLangCompute, 5, 104, R"(
layout(local_size_x=1) in;
layout(binding=0,rg32ui) uniform uimage2DArray data;
void main(){ivec3 extent=imageSize(data);imageStore(data,extent-ivec3(1),uvec4(1u));}
)"},
    {Stage::EShLangFragment, 4, 95, R"(
layout(binding=0) uniform sampler3D volume;
layout(location=0) out vec4 value;
void main(){value=texelFetch(volume,textureSize(volume,0)-ivec3(1),0);}
)"},
    {Stage::EShLangCompute, 5, 28, R"(
layout(local_size_x=1) in;
layout(std140,binding=0) uniform Scene{mat2 transform[2];vec2 shift[2];}scene;
layout(std430,binding=1) buffer Output{vec2 p[2];}data;
void main(){data.p[0]=scene.transform[1]*scene.shift[0];}
)"},
    {Stage::EShLangFragment, 4, 106, R"(
layout(binding=0) uniform sampler2DArray images;
layout(location=0) out vec4 result;
void main(){result=textureLod(images,vec3(0.0),float(textureQueryLevels(images)-1));}
)"},
    {Stage::EShLangCompute, 5, 115, R"(
#extension GL_AMD_gpu_shader_half_float : require
layout(local_size_x=1) in;
layout(std430,binding=0) buffer D {float16_t table[4];float value;} d;
void main(){d.table[1]=float16_t(d.value)+1.0hf;d.value=float(d.table[1]);}
)"},
    {Stage::EShLangCompute, 5, 124, R"(
#extension GL_AMD_gpu_shader_half_float : require
layout(local_size_x=1) in;
layout(std430,binding=0) buffer D {uint value;} d;
void main(){f16vec2 x=unpackFloat2x16(d.value);d.value=packFloat2x16(ldexp(x,ivec2(1)));}
)"},
    {Stage::EShLangCompute, 5, 62, R"(
#extension GL_AMD_gpu_shader_half_float : require
layout(local_size_x=1) in;
layout(std140,binding=0) uniform A {f16mat2 m[2];} a;
layout(std430,binding=1,row_major) buffer D {f16mat2 m[2];} d;
void main(){d.m[0]=a.m[1];}
)"},
    {Stage::EShLangFragment, 4, 129, R"(
#extension GL_AMD_gpu_shader_half_float : require
layout(location=0) in f16vec2 a;
layout(location=0) out f16vec2 b;
void main(){b=a+f16vec2(0.5hf);}
)"},
    {Stage::EShLangVertex, 0, 62, R"(
layout(location=0) out VertexData{vec2 p;vec2 uv;} v;
void main(){v.p=vec2(2);v.uv=vec2(3);gl_Position=vec4(v.p,v.uv);}
)"},
    {Stage::EShLangFragment, 4, 62, R"(
in VertexData{layout(location=2) vec2 uv;layout(location=1) flat int k;} v;
layout(location=0) out vec4 color;
void main(){color=vec4(v.uv,float(v.k),1);}
)"},
    {Stage::EShLangCompute, 5, 62, R"(
layout(local_size_x=1) in;
struct Item{float a;mat2x3 m[2];};
layout(std140,binding=0,row_major) uniform A{Item data[2];} a;
layout(std430,binding=1,column_major) buffer B{Item data[2];} b;
void main(){b.data[0]=a.data[1];}
)"},
    {Stage::EShLangFragment, 4, 210, R"(
layout(location=0) in float a;
layout(location=0) out float b;
void main(){b=dFdxFine(a);}
)"},
    {Stage::EShLangVertex, 0, 62, R"(
layout(location=0,xfb_buffer=1,xfb_offset=4) out Data {
    vec4 a; layout(xfb_offset=32) vec2 b; float c;
} v;
layout(location=4,xfb_buffer=1,xfb_offset=48) out float d[2];
void main(){v.a=vec4(1);v.b=vec2(2);v.c=3.;d=float[2](4.,5.);gl_Position=v.a;}
)"},
    {Stage::EShLangCompute, 5, 4473, R"(
#extension GL_EXT_ray_query : require
layout(local_size_x=1) in;
layout(binding=0) uniform accelerationStructureEXT scene;
layout(std430,binding=1) buffer Results {uint value;} results;
void main(){
    rayQueryEXT query;
    rayQueryInitializeEXT(query,scene,0u,255u,vec3(0),0.5,vec3(0,0,1),10.0);
    while(rayQueryProceedEXT(query)){
        if(rayQueryGetIntersectionTypeEXT(query,false)==0u) rayQueryConfirmIntersectionEXT(query);
    }
    results.value=rayQueryGetIntersectionTypeEXT(query,true);
}
)"},
    {Stage::EShLangClosestHit, 5316, 84, R"(
layout(location=0) rayPayloadInEXT vec3 color;
void main(){
    mat3x4 m=gl_WorldToObject3x4EXT;
    mat4x3 n=gl_WorldToObjectEXT;
    color=vec3(m[0].x,n[0].y,gl_HitTEXT+gl_RayTmaxEXT);
}
)"},
    {Stage::EShLangRayGen, 5313, 4447, R"(
#extension GL_ARB_gpu_shader_int64 : require
layout(shaderRecordEXT) buffer Record {uint64_t handle; vec3 origin;};
layout(location=1) rayPayloadEXT vec4 result;
void main(){traceRayEXT(accelerationStructureEXT(handle),0u,255u,0u,0u,0u,origin,0.1,vec3(1),1.0,1);}
)"},
    {Stage::EShLangCallable, 5318, 4446, R"(
layout(location=0) callableDataInEXT Record {uint token;};
void main(){token+=gl_LaunchIDEXT.x;executeCallableEXT(1u,0);}
)"},
    {Stage::EShLangMesh, 5365, 5295, R"(
layout(local_size_x=1) in;
layout(points,max_vertices=1,max_primitives=1) out;
perprimitiveEXT layout(location=0) out Output {vec4 value;} o[];
void main(){
    SetMeshOutputsEXT(1u,1u);
    gl_MeshVerticesEXT[0].gl_Position=vec4(0,0,0,1);
    gl_MeshVerticesEXT[0].gl_PointSize=1.0;
    gl_MeshVerticesEXT[0].gl_ClipDistance[2]=1.0;
    gl_MeshPrimitivesEXT[0].gl_CullPrimitiveEXT=false;
    gl_PrimitivePointIndicesEXT[0]=0u;
    o[0].value=vec4(1);
}
)"},
    {Stage::EShLangFragment, 4, 5380, R"(
#extension GL_EXT_demote_to_helper_invocation : require
layout(location=0) out float color;
void main(){if(gl_SampleID==0) demote; color=helperInvocationEXT()?1.0:0.0;}
)"},
    {Stage::EShLangCompute,
     5, 129,
     R"(
layout(local_size_x=1) in;
layout(std430,binding=0) buffer Values {double x;dvec2 y;} b;
void main(){b.x=b.x+1.0000000000000002lf;b.y=dvec2(b.x,-2.25lf);}
)", "double"},
    {Stage::EShLangCompute,
     5, 114,
     R"(
#extension GL_EXT_shader_explicit_arithmetic_types : require
layout(local_size_x=1) in;
layout(std430,binding=0) buffer Values {uint bits;int64_t a;uint64_t b;} b;
void main(){int8_t low=int8_t(b.bits);b.a=int64_t(low);b.b=uint64_t(low)+0x100000002ul;}
)", "extension"},
    {Stage::EShLangCompute,
     5, 205,
     R"(
#extension GL_EXT_shader_explicit_arithmetic_types : require
layout(local_size_x=1) in;
layout(std430,binding=0) buffer Values {uint bits;int count;} b;
void main(){b.count=int(bitCount(uint16_t(b.bits)));}
)", "population"},
    {Stage::EShLangFragment, 4, 105, R"(
layout(binding=0) uniform sampler2D tex;
layout(location=0) out vec2 color;
vec2 lod(sampler2D image){return textureQueryLod(image,vec2(0.5));}
void main(){color=lod(tex);})"},
    {Stage::EShLangFragment, 4, 96, R"(
layout(binding=0) uniform sampler2D tex;
layout(location=0) out vec4 color;
void main(){color=textureGather(tex,vec2(0.5))+textureGather(tex,vec2(0.25),2);})"},
};

/**
 * @brief Checks every finite half and both sides of each representable midpoint.
 * @return True for exact decoding, nearest-even rounding, overflow and nonfinite values.
 */
bool CheckHalf() {
    using XOS::Glsl::Detail::HalfBits;
    const auto decode = [](unsigned bits) {
        const int exponent = int(bits >> 10);
        return std::ldexp(
            double((bits & 1023u) + (exponent ? 1024u : 0u)), exponent ? exponent - 25 : -24);
    };
    for (unsigned bits = 0; bits < 0x7c00; ++bits) {
        const double   value  = decode(bits);
        const double   next   = bits == 0x7bff ? 65536.0 : decode(bits + 1);
        const double   middle = (value + next) * 0.5;
        const unsigned even   = bits + (bits & 1u);
        if (HalfBits(value) != bits || HalfBits(-value) != (bits | 0x8000u) ||
            HalfBits(middle) != even || HalfBits(-middle) != (even | 0x8000u) ||
            HalfBits(std::nextafter(middle, value)) != bits ||
            HalfBits(std::nextafter(middle, next)) != bits + 1) {
            return false;
        }
    }
    return HalfBits(std::numeric_limits<double>::infinity()) == 0x7c00u &&
           (HalfBits(std::numeric_limits<double>::quiet_NaN()) & 0x7fffu) == 0x7e00u;
}

/**
 * @brief Walks complete instruction boundaries and checks stage and operation identity.
 * @param shader Expected model and opcode.
 * @param words Owned output borrowed for this check.
 * @return True for a complete module with the expected entry and instruction.
 */
bool Inspect(const Shader& shader, std::span<const std::uint32_t> words) {
    if (words.size() < 5 || words[0] != 0x07230203 || words[3] < 2 || words[4]) {
        return false;
    }

    /*
     * Skip the header and advance only by validated, nonzero instruction sizes.
     */
    bool       entry     = false;
    bool       operation = false;
    unsigned   buffers   = 0;
    unsigned   strides   = 0;
    unsigned   offsets   = 0;
    bool       xfb       = false;
    const bool capture =
        std::string_view(shader.source_).find("xfb_buffer") != std::string_view::npos;
    for (std::size_t offset = 5; offset < words.size();) {
        const auto count  = words[offset] >> 16;
        const auto opcode = words[offset] & 0xffff;
        if (!count || count > words.size() - offset) {
            return false;
        }
        if (opcode == 15) {
            entry = count >= 5 && words[offset + 1] == shader.model_;
        }
        if (capture) {
            if (opcode == 16 && count == 3 && words[offset + 2] == 11) {
                xfb = true;
            } else if (opcode == 71 && count == 4) {
                const auto decoration = words[offset + 2];
                const auto value      = words[offset + 3];
                buffers += decoration == 36 && value == 1;
                strides += decoration == 37 && value == 56;
                offsets += decoration == 35 && value == 48;
            } else if (opcode == 72 && count == 5 && words[offset + 3] == 35) {
                constexpr unsigned expected[] = {4, 32, 40};
                const auto         index      = words[offset + 2];
                offsets += index < 3 && words[offset + 4] == expected[index];
            }
        }
        if (opcode == shader.opcode_) {
            operation = true;
        }
        offset += count;
    }
    return entry && operation &&
           (!capture || (xfb && buffers == 2 && strides == 2 && offsets == 4));
}

/**
 * @brief Measures only repeated lowering and checks for upstream arena requests.
 * @param program Checked program borrowed from the live compiler.
 * @param words Already populated output whose capacity should be reused.
 * @return False if allocation or emission fails.
 */
bool Measure(const GLSL::Program& program, Words& words) {
    /*
     * This single-threaded executable temporarily forbids PMR heap fallback.
     */
    constexpr unsigned kIterations = 30000;
    const auto*        buffer      = words.data();
    auto*              previous = std::pmr::set_default_resource(std::pmr::null_memory_resource());
    const auto         start    = std::chrono::steady_clock::now();
    bool               success  = true;
    try {
        for (unsigned i = 0; i < kIterations; ++i) {
            if (!Emitter::GenerateValidated(program, words) || words.data() != buffer) {
                success = false;
                break;
            }
        }
    } catch (const std::bad_alloc&) {
        success = false;
    }
    std::pmr::set_default_resource(previous);
    const auto elapsed = std::chrono::steady_clock::now() - start;
    std::cout << std::chrono::duration<double, std::nano>(elapsed).count() / kIterations
              << " ns per validated vertex AST\n";
    return success;
}

/**
 * @brief Checks a frontend-to-binary round trip with source text removed from the program view.
 * @param compiler Reusable frontend.
 * @param index Position in the fixture table.
 * @return True for repeatable output and successful optional validation export.
 */
bool Check(GLSL::Compiler& compiler, std::size_t index) {
    const auto& shader = kShaders[index];
    std::string source = "#version 460\n";
    if (shader.stage_ >= Stage::EShLangTask) {
        source += "#extension GL_EXT_mesh_shader : require\n";
    } else if (shader.stage_ >= Stage::EShLangRayGen) {
        source += "#extension GL_EXT_ray_tracing : require\n";
    }
    source += shader.source_;
    GLSL::CompileOptions options;
    options.stage_    = shader.stage_;
    options.target_   = GLSL_TARGET_VULKAN_1_2;
    const auto parsed = compiler.Compile(source, options);
    if (!parsed || GLSL::Program::CheckLink({parsed})) {
        std::cerr << compiler.GetDiagnostics();
        return false;
    }

    /*
     * All information needed by the backend must survive an AST-only handoff.
     */
    const GLSL::Program       program(parsed.GetRoot(), {}, shader.stage_);
    GLSL::Codegen::Diagnostic error;
    Words                     words;
    if (!XOS::Glsl::Test::CheckSource(program, index) ||
        !Emitter::Generate(program, words, &error) || !Inspect(shader, words)) {
        std::cerr << error.message_ << "\n";
        return false;
    }
    const auto original = words;
    if (!Emitter::GenerateValidated(program, words, &error) || words != original ||
        !error.message_.empty()) {
        return false;
    }
    if (const auto* directory = std::getenv("GLSL_SPIRV_DUMP")) {
        auto path = std::filesystem::path(directory);
        if (shader.numeric_.empty()) {
            path /= std::to_string(index) + ".spv";
        } else {
            path /= "numeric";
            std::filesystem::create_directories(path);
            std::ofstream input(path / (std::string(shader.numeric_) + ".comp"));
            input << source;
            input.close();
            if (!input) {
                return false;
            }
            path /= std::string(shader.numeric_) + ".spv";
        }
        std::ofstream output(path, std::ios::binary);
        output.write(
            reinterpret_cast<const char*>(words.data()),
            std::streamsize(words.size() * sizeof(words.front())));
        output.close();
        if (!output) {
            return false;
        }
    }
    return index != 0 || !std::getenv("GLSL_SPIRV_BENCH") || Measure(program, words);
}

/**
 * @brief Verifies that unsupported types and invalid programs retain the previous output.
 * @param compiler Reusable frontend.
 * @return True when both failures have useful diagnostics.
 */
bool CheckErrors(GLSL::Compiler& compiler) {
    GLSL::CompileOptions options;
    options.source_name_ = "unsupported.vert";
    const auto program =
        compiler.Compile("#version 450\nin vec4 p;void main(){gl_Position=p;}", options);
    GLSL::Codegen::Diagnostic error;
    Words                     words{42};
    return program && !Emitter::Generate(program, words, &error) && error.line_ == 2 &&
           error.file_ == options.source_name_ && !error.message_.empty() &&
           !Emitter::Generate({}, words, &error) && !error.message_.empty() && words == Words{42};
}

}

/**
 * @brief Runs all stage fixtures through one compiler instance.
 * @return Zero when every positive and negative case passes.
 */
int main() {
    GLSL::Compiler compiler;
    if (!CheckHalf()) {
        std::cerr << "Half-precision literal conversion failed\n";
        return 1;
    }
    for (std::size_t i = 0; i < std::size(kShaders); ++i) {
        if (!Check(compiler, i)) {
            std::cerr << "Shader fixture " << i << " failed\n";
            return 1;
        }
    }
    if (std::getenv("GLSL_SPIRV_BENCH") && !XOS::Glsl::Test::MeasureCompute()) {
        return 1;
    }
    if (!XOS::Glsl::Test::CheckSemantics()) {
        return 1;
    }
    if (!CheckErrors(compiler)) {
        std::cerr << "Diagnostic checks failed\n";
        return 1;
    }
    std::cout << std::size(kShaders) << " SPIR-V fixtures passed\n";
    return 0;
}
