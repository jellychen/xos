/**
 * @file material-program.h
 * @brief Bind Metal material expressions to lighting gains and a signed shading normal.
 */

#ifndef NXR_NERION_RENDER_ADAPTER_BACKEND_METAL_SHADER_MATERIAL_PROGRAM_H
#define NXR_NERION_RENDER_ADAPTER_BACKEND_METAL_SHADER_MATERIAL_PROGRAM_H

#include "program-emitter.h"
#include "../../../../svm/view-response.h"

namespace XOS::Nerion::Detail {

/**
 * @brief Specialize each connected channel while retaining ordinary direct bindings.
 * @param response Published programs or null for a shared library.
 * @param interpret Evaluate the material program from the draw buffer.
 * @param layered Use the closure interpreter for weights and all leaf channels.
 * @return Scalar helpers, ordinary fragment channels and any required vector terminal.
 * @throws std::domain_error If an instruction cannot run in this shader stage.
 */
inline std::string
MetalMaterialFunctions(const ViewResponse* response, bool interpret, bool layered) {
    /*
     * Keep exceptional input handling in the fragment library. Specialization
     * eliminates unused helpers and never incorporates user-provided source.
     */
    std::string source;
    if (layered || interpret || (response && response->HasPrograms())) {
        source = R"msl(
float NxrScalarPower(float x, float y) {
    if (y == 0.0f) return 1.0f;
    if (x == 0.0f || (x < 0.0f && trunc(y) != y)) return 0.0f;
    float magnitude = pow(abs(x), y);
    return x < 0.0f && fmod(y, 2.0f) != 0.0f ? -magnitude : magnitude;
}

/*
 * @brief Compute an unwrapped HSV sector, preferring red at a shared maximum.
 * @param r Red channel.
 * @param g Green channel.
 * @param b Blue channel.
 * @return Hue in sixths of a turn, or zero for neutral inputs.
 */
float NxrHueSector(float r, float g, float b) {
    float peak = max(r, max(g, b));
    float span = peak - min(r, min(g, b));
    if (span == 0.0f) return 0.0f;
    return peak == r ? (g - b) / span : peak == g ? 2.0f + (b - r) / span : 4.0f + (r - g) / span;
}

float NxrScalarLog(float x, float base) {
    return x > 0.0f && base > 0.0f && base != 1.0f ? log(x) / log(base) : 0.0f;
}

float NxrSmoothMinimum(float x, float y, float width) {
    float overlap = width - abs(x - y);
    if (overlap <= 0.0f) return min(x, y);
    float t = overlap / width;
    return min(x, y) - overlap * t * t / 6.0f;
}

float NxrWrapScalar(float x, float top, float bottom) {
    float width = top - bottom;
    return width == 0.0f ? bottom : x - floor((x - bottom) / width) * width;
}

float NxrReflectScalar(float x, float span) {
    if (span == 0.0f) return 0.0f;
    float period = 2.0f * span;
    return abs(fract((x - span) / period) * period - span);
}
)msl";
    }
    /*
     * Layered draws use a shared interpreter with access to the argument
     * buffer. Keep the regular material functions free of texture arguments.
     */
    if (layered) {
        return source;
    }
    /*
     * Only PackTrace supplies code after the fixed headers. A specialized
     * shader with no normal graph has no read of that tail. The shared
     * interpreter uses the runtime length for both kinds of terminal.
     */
    const auto* normal = response ? response->normal_program_.get() : nullptr;
    if (interpret || normal) {
        source += R"msl(
#define NXR_RENDER_MATERIAL_NORMAL
/*
 * @brief Evaluate a signed vector or a broadcast scalar without channel tinting.
 * @param params First instruction of the selected graph.
 * @param count Number of instructions for interpreted layouts.
 * @param cosine Absolute incidence at the input frame.
 * @param front Geometric face orientation.
 * @param travel Distance from the camera to the fragment.
 * @param cameraPosition Fragment coordinates in the camera frame.
 * @param hitFields Geometry attributes before this graph changes the normal.
 * @return Raw terminal value before any socket-specific conversion.
 */
float3 NxrMaterialSignal(constant float4* params, uint count, float cosine, bool front,
                         float travel, float3 cameraPosition, NxrGeometryFrame hitFields) {
)msl";
        if (interpret) {
            source += "    float lanes[" + std::to_string(ShaderProgram::kLanes) + R"msl(];
    float result = 0.0f;
    for (uint i = 0; i < count; ++i) {
        float4 row = params[i];
        uint flags = uint(row.x);
        float a = (flags & 64u) ? lanes[uint(row.y)] : row.y;
        float b = (flags & 128u) ? lanes[uint(row.z)] : row.z;
        float c = (flags & 256u) ? lanes[uint(row.w)] : row.w;
        switch (flags & 63u) {
)msl";
            source += EmitMetalCases();
            source += R"msl(
        case 46: return float3(a, b, c);
        default: return float3(0.0f);
        }
        if (flags & 512u) result = saturate(result);
        lanes[flags >> 10u] = result;
    }
    return float3(result);
)msl";
        } else {
            source += EmitMetalProgram(*normal);
            if (!normal->ReturnsColor()) {
                source += "    return float3(result);\n";
            }
        }
        source += "}\n";
    }
    for (unsigned slot = 0; slot < ViewResponse::COUNT; ++slot) {
        const auto* program = response ? response->programs_[slot].get() : nullptr;
        const auto  name    = "NxrMaterialChannel" + std::to_string(slot);
        if (interpret && slot != 0) {
            source += "#define " + name + " NxrMaterialChannel0\n";
            continue;
        }
        if (!interpret && !program) {
            source += "#define " + name + " NxrAngularTint\n";
            continue;
        }
        source +=
            "float3 " + name +
            R"msl((constant float4* rows, float3 normal, float3 view, bool front, float travel, float3 cameraPosition, NxrGeometryFrame hitFields) {
)msl";
        if (interpret) {
            /*
             * The same material may use fixed bindings in its other channels.
             */
            source += R"msl(
    if (rows[0].w != -0.25f) return NxrAngularTint(rows, normal, view, front, travel, cameraPosition, hitFields);
)msl";
        }
        source += R"msl(
    constant float4* params = rows + uint(rows[0].x);
    float cosine = abs(dot(normal, view));
)msl";

        if (!interpret && program->ReturnsColor()) {
            source += EmitMetalProgram(*program);
            source += "}\n";
            continue;
        }
        if (interpret) {
            source += R"msl(
    const float3 value = NxrMaterialSignal(params, uint(rows[0].y), cosine, front,
                                          travel, cameraPosition, hitFields);
    if (rows[1].w == 0.0f) return value;
    const float result = value.x;
)msl";
        } else {
            source += EmitMetalProgram(*program);
            source += "    if (rows[1].w == 0.0f) return float3(result);\n";
        }
        source += R"msl(
    return mix(rows[1].xyz, rows[2].xyz, rows[1].w > 0.0f ? saturate(result) : result);
}
)msl";
    }
    return source;
}

}  // namespace XOS::Nerion::Detail

#endif
