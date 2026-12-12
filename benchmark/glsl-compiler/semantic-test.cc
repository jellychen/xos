/**
 * @file semantic-test.cc
 * @brief Checks optimized and unoptimized AST round trips and prepares independent device oracles.
 */

#include "semantic-test.h"
#include "../../components/glsl/compiler/ast/bundle/bundle.h"
#include "../../components/glsl/compiler/compiler.h"
#include "../../components/glsl/compiler/program/codegen/emitter/glsl/glsl-emitter.h"
#include "../../components/glsl/compiler/program/codegen/emitter/hlsl/hlsl-emitter.h"
#include "../../components/glsl/compiler/program/codegen/emitter/msl/msl-emitter.h"
#include "../../components/glsl/compiler/program/codegen/emitter/spir-v/spirv-emitter.h"

#include <algorithm>
#include <array>
#include <bit>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iostream>

namespace XOS::Glsl::Test {
namespace {

using Word  = std::uint32_t;
using Stage = GLSL::IrShaderStage;

/**
 * @brief Number of active invocations and two untouched trailing words.
 */
constexpr std::size_t kLanes = 4096;
using Buffer                 = std::array<Word, kLanes + 2>;

/**
 * @brief Builds one stable corpus for every compiler, optimization mode and device.
 * @return Dense small values, integer boundaries and a reproducible xorshift32 sequence.
 */
constexpr Buffer Inputs() noexcept {
    Buffer values{};
    for (Word i = 0; i < 1024; ++i) {
        values[i] = i;
    }

    /*
     * Exercise both sides of every binary power including the signed boundary.
     */
    std::size_t next = 1024;
    for (unsigned bit = 0; bit < 32; ++bit) {
        const Word pivot = Word{1} << bit;
        values[next++]   = pivot - 1;
        values[next++]   = pivot;
        values[next++]   = pivot + 1;
    }
    values[next++] = 0xfffffffeu;
    values[next++] = 0xffffffffu;
    Word state     = 0x92d68ca2u;
    while (next < kLanes) {
        state ^= state << 13;
        state ^= state >> 17;
        state ^= state << 5;
        values[next++] = state;
    }
    values[kLanes]     = 0xdeadbeefu;
    values[kLanes + 1] = 0xa5a55a5au;
    return values;
}

/**
 * @brief Input words shared by both host references and device dispatches.
 */
constexpr Buffer kInputs = Inputs();

/**
 * @brief Defines the kernel body and its independent unsigned integer reference function.
 */
struct Kernel {
    /**
     * @brief Stable name, helper declarations and statements between the load and store.
     */
    const char* name_;
    const char* helpers_;
    const char* body_;

    /**
     * @brief Maps a single input word to its expected result.
     */
    Word (*expected_)(Word);

    /**
     * @brief Restricts fixtures with aggregates or shared memory to the binary backend.
     */
    bool binary_only_ = false;

    /**
     * @brief Optional alternative buffer members for complete custom kernel bodies.
     */
    const char* members_ = nullptr;
};

/**
 * @brief Uses bounded loops, exact floating point values and defined integer arithmetic.
 */
constexpr Kernel kKernels[] = {
    {"specialization",
     "layout(constant_id=0) const bool invert=false;layout(constant_id=1) const uint shift=3u;", "x=invert?~(x+shift):x+shift;",
     [](Word x) { return x + 3u; },
     true},
    {"packedHalf",
     "", "vec2 a=vec2(float(x&255u),-0.5);uint p=packHalf2x16(a);"
     "vec2 v=unpackHalf2x16(p);x=uint(v.x)+(p>>16u);", [](Word x) { return (x & 255u) + 0xb800u; },
     true},
    {"publish",
     "shared uint a[8];", "uint j=gl_LocalInvocationID.x;a[j]=x;memoryBarrierShared();"
     "barrier();buf.data[i]=a[j]+3u;memoryBarrierBuffer();x=buf.data[i];", [](Word x) { return x + 3u; },
     true},
    {"copyOut",
     "uint stepValue(inout uint a, out uint b){uint v=a;a+=3u;b=v^9u;return v;}", "uint a[2]=uint[2](x,1u);uint j=0u;uint b;uint c=stepValue(a[j++],b);x=c+a[0]+b+j;",
     [](Word x) { return x + x + 4u + (x ^ 9u); },
     true},
    {"nestedCall",
     "void sub(inout uint a){a ^= 19u;}void change(inout uint n){sub(n);n+=2u;}", "change(buf.data[i]);x=buf.data[i];",
     [](Word x) { return (x ^ 19u) + 2u; },
     true},
    {"arrayLength",
     "", "x ^= uint(buf.data.length());",
     [](Word x) { return x ^ Word(kInputs.size()); },
     true},
    {"nestedBlock",
     "struct Cell {uvec2 xy; uint z[2];};", "if(i<1024u){uint k=i; Cell t=buf.cells[k++];t.xy ^= uvec2(19u);"
     "t.z[0]^=19u;t.z[1]^=19u;if(k!=i+1u)t.xy=uvec2(0);buf.cells[i]=t;}", [](Word x) { return x ^ 19u; },
     true, "Cell cells[];"},
    {"nestedArray",
     "", "if(i<1024u){uint a[2][2]=buf.items[i];"
     "a[0][0]+=7u;a[0][1]+=7u;a[1][0]+=7u;a[1][1]+=7u;buf.items[i]=a;}", [](Word x) { return x + 7u; },
     true, "uint items[1024][2][2];"},
    {"atomicChain",
     "", "uint a=atomicAdd(buf.data[i],17u);"
     "uint b=atomicCompSwap(buf.data[i],x+17u,~x);uint c=atomicXor(buf.data[i],3u);"
     "uint d=atomicExchange(buf.data[i],1u);x=a+b+c+d;", [](Word x) { return x + (x + 17u) + ~x + (~x ^ 3u); },
     true},
    {"atomicExtrema",
     "shared int a[8];", "uint j=gl_LocalInvocationID.x; int v=int(x&255u)-100;"
     "atomicExchange(a[j],v); int p=atomicMax(a[j],-7);int q=atomicMin(a[j],11);"
     "uint r=uint(atomicOr(a[j],0));x=uint(p)^uint(q)^r;", [](Word x) {
         const int v = int(x & 255u) - 100;
         return Word(v) ^ Word(std::max(v, -7)) ^ Word(std::clamp(v, -7, 11));
     }, true},
    {"bitFields",
     "", "uint y=bitfieldExtract(x,5,8);x=bitfieldInsert(x,y,16,8);",
     [](Word x) { return (x & 0xff00ffffu) | (((x >> 5) & 255u) << 16); },
     true},
    {"bitPositions",
     "", "x=uint(findLSB(x))^uint(findMSB(x));",
     [](Word x) { return x ? Word(std::countr_zero(x)) ^ Word(31 - std::countl_zero(x)) : 0u; },
     true},
    {"splitFloat",
     "", "float f=float(x&255u)+0.75;float a[2];int j=0;"
     "float b=modf(f,a[j++]);int e;float "
     "m=frexp(f,e);x=uint(ldexp(m,e))+uint(a[0])+uint(b*4.0)+uint(j);", [](Word x) { return (x & 255u) * 2u + 4u; },
     true},
    {"matrixResize",
     "", "mat2 a=mat2(float(x&255u));mat3 b=mat3(a);mat2 c=mat2(b);"
     "x=uint(b[2][2]+c[0][0]+b[1][2]+b[2][1]);", [](Word x) { return (x & 255u) + 1u; },
     true},
    {"matrixColumns",
     "", "mat2 a=mat2(float(x&255u),1.0,2.0,3.0);"
     "mat2 b=matrixCompMult(a,a);mat2 c=-a+b+2.0;"
     "uint j=x&1u;x=uint(c[j][0]+(b+a)[j][1]);", [](Word x) {
         const Word a = x & 255u;
         return x & 1u ? 16u : a * a - a + 4u;
     }, true},
    {"constantGrid",
     "", "const uint a[2][2]=uint[2][2](uint[2](4u,5u),uint[2](6u,7u));"
     "x=a[(x>>1u)&1u][x&1u];", [](Word x) { return 4u + (x & 3u); },
     true},
    {"selectLanes",
     "", "uvec2 v=uvec2(x,~x);bvec2 b=lessThan(v,uvec2(32u));"
     "uvec2 r=mix(v,uvec2(7u),b);x=r.x^r.y;", [](Word x) { return (x < 32u ? 7u : x) ^ (~x < 32u ? 7u : ~x); },
     true},
    {"vectorLogic",
     "", "bvec2 b=not(equal(uvec2(x,x&3u),uvec2(1u,2u)));"
     "if(all(b))x+=11u;", [](Word x) { return x != 1u && (x & 3u) != 2u ? x + 11u : x; },
     true},
    {"realModulo",
     "", "vec2 v=mod(vec2(float(x&255u),-3.0),4.0);x=uint(v.x+v.y);",
     [](Word x) { return (x & 3u) + 1u; },
     true},
    {"fixedData",
     "", "buf.data[i]^=13u;",
     [](Word x) { return x ^ 13u; },
     true, "uint data[4096];"},
    {"bitCount", "", "x=uint(bitCount(x));", [](Word x) { return Word(std::popcount(x)); }},
    {"bitReverse",
     "", "x=bitfieldReverse(x);",
     [](Word x) {
         Word reversed = 0;
         for (unsigned i = 0; i < 32; ++i) {
             reversed = (reversed << 1) | (x & 1u);
             x >>= 1;
         }
         return reversed;
     }},
    {"bitsVector",
     "", "ivec2 n=bitCount(uvec2(x, x&255u)); x=uint(n.x*64+n.y);",
     [](Word x) { return Word(std::popcount(x) * 64 + std::popcount(x & 255u)); }},
    {"floatBits",
     "", "x=floatBitsToUint(float(x&65535u));",
     [](Word x) { return std::bit_cast<Word>(float(x % 65536)); }},
    {"bitsFloat",
     "", "x=uint(uintBitsToFloat((x&8388607u)|1065353216u)*8388608.0);",
     [](Word x) { return (x % 8388608u) + 8388608u; }},
    {"signedBits",
     "", "x=uint(floatBitsToInt(intBitsToFloat(int(x&8388607u)|1065353216)));",
     [](Word x) { return (x % 8388608u) + 1065353216u; }},
    {"uintBounds",
     "", "x=clamp(max(x,33u),10u,4294967200u);",
     [](Word x) { return std::clamp(x, 33u, 4294967200u); }},
    {"vectorBounds",
     "", "uvec2 u=clamp(uvec2(x,~x),32u,70000u); x=u.x*3u+u.y;",
     [](Word x) { return 3 * std::clamp(x, 32u, 70000u) + std::clamp(~x, 32u, 70000u); }},
    {"intBounds",
     "", "int n=int(x&1023u)-512; x=uint(abs(min(max(n,-311),201)));",
     [](Word x) { return Word(std::abs(std::clamp(int(x % 1024) - 512, -311, 201))); }},
    {"intSign",
     "", "x=uint(1+sign(int(x&255u)-128));",
     [](Word x) { return (x & 255u) < 128u    ? 0u
                         : (x & 255u) == 128u ? 1u
                                              : 2u; },
     true},
    {"unpack",
     "", "vec4 c=unpackUnorm4x8(x); x=packUnorm4x8(c.bgra);",
     [](Word x) { return (x & 0xff00ff00u) | ((x & 255u) << 16) | ((x >> 16) & 255u); },
     true},
    {"bits",
     "", "x = ((x * 2654435761u) ^ (x << 13u)) + (x >> 2u);",
     [](Word x) { return ((x * 2654435761u) ^ (x * 8192u)) + x / 4u; }},
    {"unsignedDivision",
     "", "x = (x / 97u) ^ ((x % 97u) << 24u);",
     [](Word x) {
         auto q = x / 97u;
         return q ^ ((x - q * 97u) * 16777216u);
     }},
    {"rotate",
     "", "uint n=x&31u; x=(x<<n)|(x>>((32u-n)&31u));",
     [](Word x) { return std::rotl(x, int(x % 32)); }},
    {"highBit",
     "", "x=x>=2147483648u ? ~x : x ^ 2147483648u;",
     [](Word x) { return x >> 31 ? 0xffffffffu - x : x + 0x80000000u; }},
    {"signed",
     "", "int n = int(x & 1023u) - 385; x = uint(200 + n / 3 + (n < 0 ? 7 : 0));",
     [](Word x) {
         x %= 1024;
         return Word(200 + (int(x) - 385) / 3 + (x < 385 ? 7 : 0));
     }},
    {"branches",
     "#define SCALE(v) ((v)*3u)\n", R"(
        if (true) {
            if (x % 5u == 0u) x = SCALE(x);
            else if (x < 200u) x += 11u;
            else x -= 7u;
        } else x = 0u;)",
     [](Word x) { return x % 5 == 0 ? 3 * x
                         : x < 200  ? x + 11
                                    : x - 7; }},
    {"loops",
     "", R"(
        uint n = x % 9u;
        for (uint j=0u; j<n; ++j) {
            if (j==2u) continue;
            if (j==6u) break;
            x += j;
        })",
     [](Word x) {
         constexpr Word kSums[] = {0, 0, 1, 1, 4, 8, 13, 13, 13};
         return x + kSums[x % 9];
     }},
    {"nested",
     "", R"(
        uint j = 0u;
        do {
            uint k = 0u;
            while (k < j) { x += k+1u; k++; }
            ++j;
        } while (j < 5u);)",
     [](Word x) { return x + 20u; }},
    {"calls",
     R"(
        uint pick(uint v){if(v<128u) return v+7u; return v/2u;}
        uint twice(uint v){return pick(v)*2u;}
        )", "x = pick(twice(x));",
     [](Word x) {
         Word n = x < 128 ? 2 * x + 14 : x & ~1u;
         return n < 128 ? n + 7 : n / 2;
     }},
    {"swizzle",
     "", "uvec2 v=uvec2(x, x+5u); v.xy=v.yx; x=v.x*3u+v.y;",
     [](Word x) { return x * 4u + 15u; }},
    {"float",
     "", "vec2 v=vec2(float(x & 65535u), 4.0); x=uint(dot(v,vec2(2.0,3.0))+sqrt(16.0));",
     [](Word x) { return (x % 65536) * 2u + 16u; }},
    {"updates", "", "uint y=x++; uint z=++x; x=y*2u+z;", [](Word x) { return x * 3u + 2u; }},
    {"short",
     "", "uint y=0u; if ((x<300u && ++y>0u) || x>500u) x+=10u; x+=y;",
     [](Word x) {
         return x + (x < 300 ? 11u : x > 500 ? 10u : 0u);
     }},
    {"choice",
     "", "uint y=7u; uint z=x<300u ? ++y : 4u; x+=y+z;",
     [](Word x) { return x + (x < 300 ? 16u : 11u); }},
    {"nestedChoice",
     "", R"(
        uint y = 1u;
        x += (x < 300u ? (x < 100u ? ++y : 11u) : (x > 500u ? 21u : ++y));
        x += y;)",
     [](Word x) {
         return x + (x < 100 ? 4u : x < 300 ? 12u : x <= 500 ? 4u : 22u);
     }},
    {"loopTest",
     "", R"(
        uint y=0u;
        for(uint j=0u; j<4u && ++y<9u; ++j){
            if(j==2u) continue;
            x+=j;
        }
        x+=y;)",
     [](Word x) { return x + 8u; }},
    {"loopTail",
     "", R"(
        uint y=0u;
        uint j=0u;
        do {
            ++j;
            if(j==2u) continue;
            x+=j;
        } while(j<4u && ++y<9u);
        x+=y;)",
     [](Word x) { return x + 11u; }},
    {"sequence", "", "uint y=0u; x+=(++y, (y>0u ? y+2u : 8u));", [](Word x) { return x + 3u; }},
    {"equality",
     "", "uvec2 v=uvec2(x & 7u, 5u); x+=v==uvec2(1u,5u)?7u:3u;",
     [](Word x) { return x + (x % 8 == 1 ? 7u : 3u); }},
    {"array",
     "", "uint a[2]=uint[](x,x+2u); uint j=0u; a[j++]+=5u; x=a[0]+a[1]+j;",
     [](Word x) { return x * 2u + 8u; },
     true},
    {"matrix",
     "", "mat2 m=mat2(2.0,3.0,4.0,5.0); vec2 v=m*vec2(float(x & 65535u),2.0); x=uint(v.x+2.0*v.y);",
     [](Word x) { return (x % 65536) * 8u + 28u; },
     true},
    {"struct",
     "struct Pair { uint a; uint b; };", "Pair p=Pair(x,5u); p.b+=2u; x=p.a*p.b;",
     [](Word x) { return x * 7u; },
     true},
    {"switch",
     "", R"(
        switch(x%4u){
            case 0u: x+=3u; break;
            case 1u: x+=2u;
            case 2u: x+=7u; break;
            default: x*=2u;
        })",
     [](Word x) {
         return x % 4 == 0 ? x + 3 : x % 4 == 1 ? x + 9 : x % 4 == 2 ? x + 7 : x * 2;
     }, true},
    {"shared",
     "shared uint tile[8];", R"(
        uint j=gl_LocalInvocationIndex;
        tile[j]=j+2u;
        barrier();
        x+=tile[7u-j]+tile[j];)",
     [](Word x) { return x + 11u; },
     true},
    {"compound",
     "", "x <<= 3u; x ^= 127u; x &= 1023u; x |= 2u; x >>= 1u;",
     [](Word x) { return (((x * 8u) ^ 127u) & 1023u) / 2u | 1u; }},
};

/**
 * @brief Writes a binary or text artifact when external verification is requested.
 * @param name Relative filename.
 * @param data Contiguous elements to export.
 * @return True on success or when exporting is disabled.
 */
template <class T>
bool Export(const std::string& name, const T& data) {
    const auto* root = std::getenv("GLSL_SPIRV_DUMP");
    if (!root) {
        return true;
    }
    const auto folder = std::filesystem::path(root) / "semantic";
    std::filesystem::create_directories(folder);
    std::ofstream out(folder / name, std::ios::binary);
    out.write(
        reinterpret_cast<const char*>(data.data()),
        std::streamsize(data.size() * sizeof(data.front())));
    out.close();
    return bool(out);
}

/**
 * @brief Checks byte stability after serialization for one source backend.
 * @param name Output filename.
 * @param backend Source generator.
 * @param parsed Original AST.
 * @param loaded Reconstructed AST.
 * @return True on identical, nonempty output.
 */
bool Text(
    const std::string&   name,
    const GLSL::Codegen& backend,
    const GLSL::Program& parsed,
    const GLSL::Program& loaded) {
    GLSL::Codegen::Diagnostic error;
    std::string               first, second;
    if (!backend.Generate(parsed, first, &error) || !backend.Generate(loaded, second, &error) ||
        first.empty() || first != second) {
        std::cerr << name << " source mismatch or error " << error.message_ << "\n";
        return false;
    }
    /*
     * HLSL 5 may evaluate both sides even when the original GLSL skips one.
     */
    if (name.ends_with(".hlsl") &&
        (second.find(" && ") != std::string::npos || second.find(" || ") != std::string::npos ||
         second.find(" ? ") != std::string::npos)) {
        std::cerr << name << " lost short-circuit lowering\n";
        return false;
    }
    return Export(name, second);
}

/**
 * @brief Compiles a kernel and repeats generation from the loaded tree without source bytes.
 * @param compiler Reusable frontend with the desired optimization chain.
 * @param kernel Test inputs and independent reference.
 * @param name Artifact stem.
 * @return True on stable output and intact AST after a failed load.
 */
bool Run(GLSL::Compiler& compiler, const Kernel& kernel, const std::string& name) {
    std::string source = "#version 450\nlayout(local_size_x=8) in;\n";
    if (kernel.members_) {
        source += kernel.helpers_;
    }
    source += "\nlayout(std430,binding=1) buffer Buf { ";
    source += kernel.members_ ? kernel.members_ : "uint data[];";
    source += " } buf;\n";
    if (!kernel.members_) {
        source += kernel.helpers_;
    }
    source += "\nvoid main(){uint i=gl_GlobalInvocationID.x;\n";
    if (!kernel.members_) {
        source += "uint x=buf.data[i];\n";
    }
    source += kernel.body_;
    if (!kernel.members_) {
        source += "\nbuf.data[i]=x;";
    }
    source += "}\n";
    GLSL::CompileOptions options;
    options.stage_    = Stage::EShLangCompute;
    options.target_   = GLSL_TARGET_VULKAN_1_2;
    const auto parsed = compiler.Compile(source, options);
    if (!parsed) {
        std::cerr << compiler.GetDiagnostics();
        return false;
    }
    /*
     * Reload without source text, then verify that a truncated reload preserves ownership.
     */
    GLSL::AstBundle        bundle;
    std::vector<std::byte> bytes;
    std::string            message;
    if (!GLSL::AstBundle::Serialize(*parsed.GetRoot(), bytes, &message) ||
        !bundle.Load(bytes.data(), bytes.size(), &message)) {
        std::cerr << message << "\n";
        return false;
    }
    const GLSL::Program loaded(bundle.GetRoot(), {}, options.stage_);
    if (bundle.Load(bytes.data(), bytes.size() - 1, &message) || message.empty() ||
        bundle.GetRoot() != loaded.GetRoot()) {
        return false;
    }
    GLSL::Codegen::Diagnostic error;
    std::vector<Word>         first, second;
    if (!SpirvEmitter::Generate(parsed, first, &error) ||
        !SpirvEmitter::Generate(loaded, second, &error) || first.empty() || first != second) {
        std::cerr << name << " SPIR-V mismatch or error " << error.message_ << "\n";
        return false;
    }
    /*
     * Only active invocations transform data. Both guard words must remain byte-identical.
     */
    Buffer expected = kInputs;
    for (std::size_t i = 0; i < kLanes; ++i) {
        expected[i] = kernel.expected_(kInputs[i]);
    }
    if (!Export(name + ".comp", source) || !Export(name + ".spv", second) ||
        !Export(name + ".expected", expected)) {
        return false;
    }
    if (kernel.binary_only_) {
        return true;
    }
    return Text(name + ".450", GlslEmitter(), parsed, loaded) &&
           Text(name + ".310", GlslEmitter(GlslProfile::ES, 310), parsed, loaded) &&
           Text(name + ".hlsl", HlslEmitter(), parsed, loaded) &&
           Text(name + ".metal", MslEmitter(), parsed, loaded);
}

/**
 * @brief Tests array extents, nested declarations, extension gating and profile retention.
 * @return True if only declarations available in each language environment are accepted.
 */
bool CheckDeclarations() {
    GLSL::Compiler       compiler;
    GLSL::CompileOptions options;
    options.stage_ = Stage::EShLangVertex;
    for (const auto* input :
         {"#version 120\nuniform float a[ivec2(2)];void main(){}",
          "#version 110\nvoid main(){float a[];float x=a[5];float a[3];}",
          "#version 330\nfloat a[2][3];void main(){}",
          "#version 450\nfloat a;float a;void main(){}",
          "#version 450\nvoid main(){int a;float a;}",
          "#version 450\nstruct S{struct T{float x;} t;};void main(){}",
          "#version 450\nuniform B{layout(std140) vec2 v;};void main(){}",
          "#version 450\nvoid main(){uint x=0u;atomicAdd(x,1u);}",
          "#version 450\nlayout(location=0) out B{vec4 a;layout(location=1) float b;"
          "float c;layout(location=2) float d;} v;void main(){}",
          "#version 300 es\nuniform float f;float v=f;void main(){}",
          "#version 450\nvoid main(){for(int i=0;i<3;i++){int i=2;}}",
          "#version 450\nvoid main(){switch(1){case 0:break;default:}}",
          "#version 450\nuniform U{float a;};uniform U{float b;};void main(){}",
          "#version 450\nlayout(location=0,component=1) flat out double d;void main(){}",
          "#version 450\nlayout(location=0) flat out dvec3 a;"
          "layout(location=1,component=0) flat out double b;void main(){}",
          "#version 450\nfloat a[0];void main(){}",
          "#version 450\nfloat a[-1];void main(){}",
          "#version 450\nint n=1;float a[n];void main(){}",
          "#version 450\nvoid main(){uniform vec4 u;}",
          "#version 450\nin vec4 a=vec4(1);void main(){}",
          "#version 450\nout bool b;void main(){}",
          "#version 450\nuniform A {buffer float a;};void main(){}",
          "#version 450\nstruct S {sampler2D t;};S s;void main(){}",
          "#version 120\nin vec4 a;void main(){}",
          "#version 330\nout flat int a;void main(){}",
          "#version 330\nlayout(binding=1) uniform sampler2D a;void main(){}",
          "#version 330\nout gl_PerVertex{vec4 gl_Position;};void main(){}",
          "#version 430\nlayout(location=0,component=1) in float a;void main(){}",
          "#version 300 es\nlayout(binding=1) uniform sampler2D a;void main(){}"}) {
        const auto program = compiler.Compile(input, options);
        if (program && !GLSL::Program::CheckLink({program})) {
            std::cerr << "Unexpected declaration acceptance " << input << "\n";
            return false;
        }
    }
    for (const auto* input :
         {"#version 450\nuniform Block {uniform vec4 a;} b;void main(){}",
          "#version 450\nstruct S{sampler2D t;};struct T{S s;};uniform T u;void main(){}",
          "#version 450\nfloat a(float x){return x;}int a(int x){return x;}void main(){}",
          "#version 450\nvoid main(){float a;{int a=2;}}",
          "#version 450\nlayout(location=0) out B{layout(location=1,component=0) vec2 a;"
          "layout(location=1,component=2) vec2 b;} v;void main(){}",
          "#version 450\nvoid main(){for(int i=0;i<3;i++){{int i=2;}}}",
          "#version 450\nlayout(location=0) flat out dvec3 a;"
          "layout(location=1,component=2) flat out double b;void main(){}",
          "#version 430\nfloat a[2][3];void main(){}",
          "#version 330\n#extension GL_ARB_shading_language_420pack : require\n"
          "layout(binding=0) uniform sampler2D t;void main(){}",
          "#version 330\n#extension GL_ARB_separate_shader_objects : require\n"
          "out gl_PerVertex{vec4 gl_Position;};void main(){}",
          "#version 430\n#extension GL_ARB_enhanced_layouts : require\n"
          "layout(location=0,component=1) in float a;void main(){}",
          "#version 450\nout flat int a;void main(){}"}) {
        const auto program = compiler.Compile(input, options);
        if (!program || GLSL::Program::CheckLink({program})) {
            std::cerr << "Rejected declaration " << input << " " << compiler.GetDiagnostics()
                      << "\n";
            return false;
        }
    }
    const auto capture = compiler.Compile(
        "#version 150\n#extension GL_ARB_enhanced_layouts : require\n"
        "layout(xfb_buffer=1,xfb_offset=4,xfb_stride=24) out vec4 v;"
        "void main(){v=vec4(1.0);}",
        options);
    std::string feedback;
    if (!capture || !GlslEmitter(GlslProfile::DESKTOP, 150).Generate(capture, feedback, nullptr) ||
        feedback.find("xfb_buffer = 1") == std::string::npos ||
        feedback.find("xfb_offset = 4") == std::string::npos ||
        feedback.find("xfb_stride = 24") == std::string::npos ||
        GlslEmitter(GlslProfile::DESKTOP, 330).Generate(capture, feedback, nullptr)) {
        std::cerr << "Unexpected transform feedback translation " << feedback << "\n";
        return false;
    }
    const auto  compat = compiler.Compile("#version 450 compatibility\nvoid main(){}", options);
    std::string text;
    if (!compat || !GlslEmitter().Generate(compat, text, nullptr) ||
        text.find("#version 450 compatibility") == std::string::npos) {
        return false;
    }
    const auto viewport = compiler.Compile(
        "#version 150\n#extension GL_NV_viewport_array2 : require\n"
        "layout(viewport_relative) out int layer;void main(){layer=1;}",
        options);
    if (!viewport || !GlslEmitter(GlslProfile::DESKTOP, 150).Generate(viewport, text, nullptr) ||
        text.find("layout(viewport_relative)") == std::string::npos) {
        return false;
    }
    options.stage_    = Stage::EShLangCompute;
    const auto shared = compiler.Compile(
        "#version 460\n#extension GL_EXT_null_initializer : require\n"
        "layout(local_size_x=1) in;shared float scratch={};void main(){}",
        options);
    return shared && !GLSL::Program::CheckLink({shared});
}

/**
 * @brief Preserves diagnostics in branches that constant folding would remove.
 * @return True if optimized and unoptimized emission both reject the same subscript.
 */
bool CheckDeadBranch() {
    GLSL::Compiler       compiler;
    GLSL::CompileOptions options;
    options.target_ = GLSL_TARGET_VULKAN_1_2;
    std::string previous;
    for (bool optimize : {false, true}) {
        if (optimize) {
            compiler.UseDefaultOptimization();
        }
        const auto program = compiler.Compile(
            "#version 450\nvoid main(){if(false){vec3 a=vec3(1);float "
            "x=a[3];}gl_Position=vec4(0);}",
            options);
        const auto        issue = program.CheckSemantics();
        std::vector<Word> words{17};
        if (!program || !issue || issue->line_ != 2 || (optimize && issue->message_ != previous) ||
            SpirvEmitter::Generate(program, words, nullptr) || words != std::vector<Word>{17}) {
            return false;
        }
        previous = issue->message_;
    }
    return true;
}

/**
 * @brief Exercises invalid operand shapes, stage contracts and client-specific layouts.
 * @return True if errors are diagnosed and a subsequent valid shader still compiles.
 */
bool CheckFailures() {
    GLSL::Compiler       compiler;
    GLSL::CompileOptions options;
    options.stage_  = Stage::EShLangVertex;
    options.target_ = GLSL_TARGET_VULKAN_1_2;
    for (const auto* source :
         {"void main(){bool b=true & false;}",
          "void main(){int x=!0;}",
          "void main(){float a=1.0;bool b=a&&a;}",
          "void main(){ivec2 a=ivec2(0);a&=ivec3(1);}",
          "void main(){vec4 a=vec4(vec2(1.0),1.0);}",
          "void main(){vec2 a=vec2(1.0,2.0,3.0);}",
          "void main(){float a[2]={1.0};}",
          "void main(){int a[2][2]=int[2][2](int[2](0,1),int[1](0));}",
          "void main(){vec3 a=vec3(1.0);float b=a[3];}",
          "void main(){mat2 a=mat2(1.0);vec2 b=a[-1];}",
          "void main(){discard;}",
          "layout(constant_id=2) const uint a=1u;layout(constant_id=2) const bool b=true;void "
          "main(){}",
          "layout(location=0) in dvec4 a;layout(location=1) in float b;void main(){}",
          "layout(location=0) in mat3 a;layout(location=2) in vec4 b;void main(){}",
          "layout(location=0,component=3) in vec2 a;void main(){}",
          "layout(location=0) in vec2 a[2];layout(location=1) in float b;void main(){}",
          "layout(location=0) flat in vec4 x;void main(){}",
          "in vec3 position;void main(){gl_Position=vec4(position,1.0);}",
          "uniform vec3 world;void main(){}",
          "uniform sampler2D tex;void main(){}",
          "uniform Frame {mat4 transform;} frame;void main(){}"}) {
        const auto parsed = compiler.Compile(std::string("#version 450\n") + source, options);
        if (parsed && !GLSL::Program::CheckLink({parsed})) {
            std::cerr << "Accepted invalid program " << source << "\n";
            return false;
        }
    }
    options.stage_ = Stage::EShLangCompute;
    if (compiler.Compile("#version 450\nlayout(local_size_x=0) in;void main(){}", options)) {
        return false;
    }
    options.stage_ = Stage::EShLangVertex;
    const auto ok  = compiler.Compile(
        "#version 450\nlayout(location=0,component=0) in vec2 a;"
         "layout(location=0,component=2) in vec2 b;void main(){gl_Position=vec4(a,b);}",
        options);
    if (!ok || GLSL::Program::CheckLink({ok})) {
        return false;
    }
    options.target_   = GLSL_TARGET_SOURCE;
    const auto source = compiler.Compile(
        "#version 450\n#extension GL_ARB_gpu_shader5 : enable\n"
        "in vec3 position;void main(){gl_Position=vec4(position,1.0);}",
        options);
    std::string text;
    return source && !GLSL::Program::CheckLink({source}) &&
           GlslEmitter().Generate(source, text, nullptr) &&
           text.find("#extension GL_ARB_gpu_shader5") != std::string::npos;
}

/**
 * @brief Exercises layout, entry and overload regressions found by corpus replay.
 * @return True if shader acceptance and binary rejection match the expected rules.
 */
bool CheckProfiles() {
    GLSL::Compiler       compiler;
    GLSL::CompileOptions options;
    options.stage_ = Stage::EShLangCompute;
    options.essl_  = true;
    for (const auto* format : {"rgba16f", "rgba8", "r32f", "rg16f", "rg32f", "r8"}) {
        std::string source = "#version 310 es\nlayout(local_size_x=1) in;layout(binding=0,";
        source += format;
        source += ") uniform highp writeonly image2D img;void main(){}";
        const auto program = compiler.Compile(source, options);
        const bool allowed = std::string_view(format) == "rgba16f" ||
                             std::string_view(format) == "rgba8" ||
                             std::string_view(format) == "r32f";
        if (bool(program) != allowed) {
            std::cerr << "Unexpected ES image format result " << format << "\n";
            return false;
        }
    }
    options.essl_        = false;
    options.stage_       = Stage::EShLangVertex;
    const auto decorated = compiler.Compile(
        "#version 460\n#extension GL_EXT_maximal_reconvergence : enable\n"
        "[[random(4)]] void main() [[maximally_reconverges]] {}",
        options);
    if (!decorated || GLSL::Program::CheckLink({decorated})) {
        return false;
    }
    options.stage_ = Stage::EShLangFragment;
    for (const std::string_view version :
         {"100", "300 es", "410 core", "420 core", "450 compatibility"}) {
        std::string shader = "#version ";
        shader += version;
        shader += "\nprecision mediump float; void main(){gl_FragColor=vec4(1.0);}";
        const auto program = compiler.Compile(shader, options);
        const bool expected =
            version == "100" || version == "410 core" || version == "450 compatibility";
        if ((program && !GLSL::Program::CheckLink({program})) != expected) {
            std::cerr << "Unexpected gl_FragColor result for " << version << "\n";
            return false;
        }
    }
    const auto legacy = compiler.Compile(
        "#version 330\nuniform sampler2D tex;out vec4 color;"
        "void main(){color=texture2D(tex,uvec2(0u));}",
        options);
    if (!legacy || GLSL::Program::CheckLink({legacy})) {
        return false;
    }
    const auto modern = compiler.Compile(
        "#version 450\nuniform sampler2D tex;out vec4 color;"
        "void main(){color=texture2D(tex,vec2(0.0));}",
        options);
    if (!GLSL::Program::CheckLink({modern})) {
        return false;
    }
    options.stage_        = Stage::EShLangGeometry;
    const auto incomplete = compiler.Compile(
        "#version 450\nlayout(points) in;layout(points) out;void main(){}", options);
    if (incomplete && !GLSL::Program::CheckLink({incomplete})) {
        return false;
    }
    const auto conflict = compiler.Compile(
        "#version 450\nlayout(points,triangles_adjacency) in;"
        "layout(points,max_vertices=1) out;void main(){}",
        options);
    std::vector<Word>         words{73};
    GLSL::Codegen::Diagnostic error;
    return !SpirvEmitter::Generate(conflict, words, &error) && !error.message_.empty() &&
           words == std::vector<Word>{73};
}

/**
 * @brief Checks pipeline type agreement, duplicate stages and frontend recovery after invalid
 * input.
 * @return True when only the matching pair links.
 */
bool CheckPipeline() {
    GLSL::Compiler       vertex, fragment;
    GLSL::CompileOptions options;
    options.stage_ = Stage::EShLangVertex;
    for (const auto* invalid :
         {"#error rejected\n",
          "void main(){float x=;}",
          "void helper(){}",
          "void main(){ main(); }"}) {
        const auto                p = vertex.Compile(invalid, options);
        GLSL::Codegen::Diagnostic error;
        std::vector<Word>         words{42};
        std::string               text = "unchanged";
        if (!GLSL::Program::CheckLink({p}) || SpirvEmitter::Generate(p, words, &error) ||
            error.message_.empty() || words != std::vector<Word>{42} ||
            GlslEmitter().Generate(p, text, &error) || error.message_.empty() ||
            HlslEmitter().Generate(p, text, &error) || error.message_.empty() ||
            MslEmitter().Generate(p, text, &error) || error.message_.empty() ||
            text != "unchanged") {
            std::cerr << "Unexpectedly accepted " << invalid << "\n";
            return false;
        }
    }
    const auto vs = vertex.Compile(
        "#version 450\nlayout(location=0) out vec3 a; void "
        "main(){a=vec3(1.0);gl_Position=vec4(0.0);}",
        options);
    options.stage_ = Stage::EShLangFragment;
    const auto bad =
        fragment.Compile("#version 450\nlayout(location=0) in vec2 a; void main(){}", options);
    if (!vs || !bad || vs.CheckSemantics() || bad.CheckSemantics() ||
        !GLSL::Program::CheckLink({vs, bad}) || !GLSL::Program::CheckLink({vs, vs})) {
        return false;
    }
    const auto fs =
        fragment.Compile("#version 450\nlayout(location=0) in vec3 a; void main(){}", options);
    return fs && !GLSL::Program::CheckLink({vs, fs});
}

}

/**
 * @brief Runs the same matrix with fresh compiler state for each optimization mode.
 * @return True when every kernel and link test passes.
 */
bool CheckSemantics() {
    if (!Export("input.bin", kInputs)) {
        return false;
    }
    bool ok = CheckDeclarations() && CheckDeadBranch() && CheckFailures() && CheckProfiles() &&
              CheckPipeline();
    if (!ok) {
        std::cerr << "Pipeline checks failed\n";
    }
    for (bool optimize : {false, true}) {
        GLSL::Compiler compiler;
        if (optimize) {
            compiler.UseDefaultOptimization();
        }
        for (const auto& kernel : kKernels) {
            const auto name = std::string(kernel.binary_only_ ? "binary-" : "") + kernel.name_ +
                              (optimize ? "-opt" : "-raw");
            if (!Run(compiler, kernel, name)) {
                std::cerr << name << " failed\n";
                ok = false;
            }
        }
    }
    if (ok) {
        std::cout << 2 * std::size(kKernels) << " kernel round trips passed\n";
    }
    return ok;
}

}
