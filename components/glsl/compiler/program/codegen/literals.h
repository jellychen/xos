/**
 * @file literals.h
 * @brief Centralizes shader syntax, host runtime templates and diagnostics for all code generators.
 */

#ifndef XOS_GLSL_CODEGEN_LITERALS_H
#define XOS_GLSL_CODEGEN_LITERALS_H

#include <string_view>

namespace XOS::Glsl::Detail::Text {

/**
 * @brief Single characters appended directly to the destination string.
 */
inline constexpr char kDoubleQuote        = '"';
inline constexpr char kBackslash          = '\\';
inline constexpr char kSpace              = ' ';
inline constexpr char kCloseParen         = ')';
inline constexpr char kOpenParen          = '(';
inline constexpr char kCloseBrace         = '}';
inline constexpr char kLineFeed           = '\n';
inline constexpr char kDimensionSeparator = 'x';
inline constexpr char kDotSeparator       = '.';
inline constexpr char kFloatSuffix        = 'f';
inline constexpr char kUintSuffix         = 'u';
inline constexpr char kOpenBracket        = '[';
inline constexpr char kCloseBracket       = ']';
inline constexpr char kNot                = '!';
inline constexpr char kComplement         = '~';
inline constexpr char kVariablePrefix     = 'v';

/**
 * @brief Language directives, GLSL layouts and qualifiers.
 */
inline constexpr char kAttribute[]        = "attribute ";
inline constexpr char kBeginLayout[]      = "layout(";
inline constexpr char kBindingLayout[]    = "layout(binding = ";
inline constexpr char kBufferBlock[]      = "buffer XosBlock";
inline constexpr char kBufferLayout[]     = "layout(std430, binding = ";
inline constexpr char kCentroid[]         = "centroid ";
inline constexpr char kConst[]            = "const ";
inline constexpr char kDefaultPrecision[] = "precision highp float;\nprecision highp int;\n";
inline constexpr char kCloseParenSpace[]  = ") ";
inline constexpr char kEndMember[]        = "; ";
inline constexpr char kUniformBlock[]     = "uniform XosBlock";
inline constexpr char kStd140Binding[]    = "layout(std140, binding = ";
inline constexpr char kEsSuffix[]         = " es\n";
inline constexpr char kFlat[]             = "flat ";
inline constexpr char kFragmentColorDeclaration[] = "out vec4 xosFragColor;\n";
inline constexpr char kIn[]                       = "in ";
inline constexpr char kInputDeclaration[]         = "in;\n";
inline constexpr char kInvariant[]                = "invariant ";
inline constexpr char kLayout[]                   = "layout";
inline constexpr char kViewportRelative[]         = "layout(viewport_relative";
inline constexpr char kSecondaryViewOffset[]      = ", secondary_view_offset = ";
inline constexpr char kCopyPadding                = 'x';
inline constexpr char kXfbBufferLayout[]          = "layout(xfb_buffer = ";
inline constexpr char kXfbStrideLayout[]          = "layout(xfb_stride = ";
inline constexpr char kXfbOffsetLayout[]          = "layout(xfb_offset = ";
inline constexpr char kLocationLayout[]           = "layout(location = ";
inline constexpr char kLowPrecision[]             = "lowp ";
inline constexpr char kMediumPrecision[]          = "mediump ";
inline constexpr char kMetalHeader[]       = "#include <metal_stdlib>\nusing namespace metal;\n\n";
inline constexpr char kNoPerspective[]     = "noperspective ";
inline constexpr char kOut[]               = "out ";
inline constexpr char kOutputDeclaration[] = "out;\n";
inline constexpr char kReadOnly[]          = "readonly ";
inline constexpr char kShared[]            = "shared ";
inline constexpr char kUniform[]           = "uniform ";
inline constexpr char kVarying[]           = "varying ";
inline constexpr char kCompatibility[]     = "compatibility";
inline constexpr char kVersionCommand[]    = "version";
inline constexpr char kLocalSizeXId[]      = "local_size_x_id";
inline constexpr char kLocalSizeYId[]      = "local_size_y_id";
inline constexpr char kLocalSizeZId[]      = "local_size_z_id";
inline constexpr char kCopyPrefix[]        = "xosCopy";
inline constexpr char kEnhancedLayouts[]   = "GL_ARB_enhanced_layouts";
inline constexpr char kExtensionSeparators[] = " \t:\r\n";
inline constexpr char kExtensionRequire[]    = "require";
inline constexpr char kExtensionEnable[]     = "enable";
inline constexpr char kExtensionWarn[]       = "warn";
inline constexpr char kExtensionDisable[]    = "disable";
inline constexpr char kAllExtensions[]       = "all";
inline constexpr char kExtensionCommand[]    = "extension";
inline constexpr char kDirectiveMarker       = '#';
inline constexpr char kDirectiveSpace[]      = " \t";
inline constexpr char kVersionDirective[]    = "#version ";
inline constexpr char kWriteOnly[]           = "writeonly ";

/**
 * @brief Separators, indentation and scopes.
 */
inline constexpr char kAssign[]        = " = ";
inline constexpr char kBeginFunction[] = " {\n";
inline constexpr char kBeginIfBody[]   = ") {\n";
inline constexpr char kBeginMembers[]  = " { ";
inline constexpr char kBeginScope[]    = "{\n";
inline constexpr char kElseBlock[]     = "} else {\n";
inline constexpr char kEmpty[]         = "";
inline constexpr char kEndCall[]       = ");\n";
inline constexpr char kEndCondition[]  = ");";
inline constexpr char kEndFunction[]   = "}\n\n";
inline constexpr char kEndScope[]      = "}\n";
inline constexpr char kEndStatement[]  = ";\n";
inline constexpr char kIndent[]        = "    ";
inline constexpr char kNewline[]       = "\n";
inline constexpr char kNextClause[]    = "; ";
inline constexpr char kQuestion[]      = " ? ";
inline constexpr char kQuote[]         = "'";
inline constexpr char kSemantic[]      = " : ";
inline constexpr char kSeparator[]     = ", ";

/**
 * @brief Execution modes and SPIR-V imports.
 */
inline constexpr char kCcw[]                    = "ccw";
inline constexpr char kCw[]                     = "cw";
inline constexpr char kEarlyFragmentTests[]     = "early_fragment_tests";
inline constexpr char kEqualSpacing[]           = "equal_spacing";
inline constexpr char kFractionalEvenSpacing[]  = "fractional_even_spacing";
inline constexpr char kFractionalOddSpacing[]   = "fractional_odd_spacing";
inline constexpr char kGlslStd450[]             = "GLSL.std.450";
inline constexpr char kInvocations[]            = "invocations";
inline constexpr char kIsolines[]               = "isolines";
inline constexpr char kLineStrip[]              = "line_strip";
inline constexpr char kLines[]                  = "lines";
inline constexpr char kLinesAdjacency[]         = "lines_adjacency";
inline constexpr char kLocalSizeX[]             = "local_size_x";
inline constexpr char kLocalSizeY[]             = "local_size_y";
inline constexpr char kLocalSizeZ[]             = "local_size_z";
inline constexpr char kMaxPrimitives[]          = "max_primitives";
inline constexpr char kMaxVertices[]            = "max_vertices";
inline constexpr char kMeshNvExtension[]        = "SPV_NV_mesh_shader";
inline constexpr char kViewportMaskExtension[]  = "SPV_NV_viewport_array2";
inline constexpr char kFragmentRateExtension[]  = "SPV_KHR_fragment_shading_rate";
inline constexpr char kPerPrimitiveNV[]         = "perprimitiveNV";
inline constexpr char kGlMeshPrimitivesEXT[]    = "gl_MeshPrimitivesEXT";
inline constexpr char kGlMeshPrimitivesNV[]     = "gl_MeshPrimitivesNV";
inline constexpr char kGlMeshVerticesNV[]       = "gl_MeshVerticesNV";
inline constexpr char kGlViewIndex[]            = "gl_ViewIndex";
inline constexpr char kGlDrawIDARB[]            = "gl_DrawIDARB";
inline constexpr char kGlDrawID[]               = "gl_DrawID";
inline constexpr char kGlPrimitiveCountNV[]     = "gl_PrimitiveCountNV";
inline constexpr char kGlPrimitiveIndicesNV[]   = "gl_PrimitiveIndicesNV";
inline constexpr char kMeshExtension[]          = "SPV_EXT_mesh_shader";
inline constexpr char kPointMode[]              = "point_mode";
inline constexpr char kPoints[]                 = "points";
inline constexpr char kQuads[]                  = "quads";
inline constexpr char kStorage16Extension[]     = "SPV_KHR_16bit_storage";
inline constexpr char kRayNvExtension[]         = "SPV_NV_ray_tracing";
inline constexpr char kRayMotionExtension[]     = "SPV_NV_ray_tracing_motion_blur";
inline constexpr char kRayPositionExtension[]   = "SPV_KHR_ray_tracing_position_fetch";
inline constexpr char kRayCullExtension[]       = "SPV_KHR_ray_cull_mask";
inline constexpr char kRayQueryExtension[]      = "SPV_KHR_ray_query";
inline constexpr char kDemoteExtension[]        = "SPV_EXT_demote_to_helper_invocation";
inline constexpr char kTerminateExtension[]     = "SPV_KHR_terminate_invocation";
inline constexpr char kPrimitiveCulling[]       = "primitive_culling";
inline constexpr char kNvSuffix[]               = "NV";
inline constexpr char kGlPrimitiveID[]          = "gl_PrimitiveID";
inline constexpr char kGlPrimitiveIDIn[]        = "gl_PrimitiveIDIn";
inline constexpr char kGlSampleID[]             = "gl_SampleID";
inline constexpr char kGlSamplePosition[]       = "gl_SamplePosition";
inline constexpr char kGlSampleMaskIn[]         = "gl_SampleMaskIn";
inline constexpr char kGlSampleMask[]           = "gl_SampleMask";
inline constexpr char kGlHelperInvocation[]     = "gl_HelperInvocation";
inline constexpr char kGlSubgroupSize[]         = "gl_SubgroupSize";
inline constexpr char kGlSubgroupInvocationID[] = "gl_SubgroupInvocationID";
inline constexpr char kStorage8Extension[]      = "SPV_KHR_8bit_storage";
inline constexpr char kRayExtension[]           = "SPV_KHR_ray_tracing";
inline constexpr char kTriangleStrip[]          = "triangle_strip";
inline constexpr char kTriangles[]              = "triangles";
inline constexpr char kTrianglesAdjacency[]     = "triangles_adjacency";
inline constexpr char kVertices[]               = "vertices";

/**
 * @brief System variables.
 */
inline constexpr char kGlFragColor[]                   = "gl_FragColor";
inline constexpr char kGlFragCoord[]                   = "gl_FragCoord";
inline constexpr char kGlFragDepth[]                   = "gl_FragDepth";
inline constexpr char kGlFrontFacing[]                 = "gl_FrontFacing";
inline constexpr char kGlGlobalInvocationID[]          = "gl_GlobalInvocationID";
inline constexpr char kGlHitKindEXT[]                  = "gl_HitKindEXT";
inline constexpr char kGlHitTEXT[]                     = "gl_HitTEXT";
inline constexpr char kGlIn[]                          = "gl_in";
inline constexpr char kGlInstanceID[]                  = "gl_InstanceID";
inline constexpr char kGlInstanceIndex[]               = "gl_InstanceIndex";
inline constexpr char kGlInvocationID[]                = "gl_InvocationID";
inline constexpr char kGlLaunchIDEXT[]                 = "gl_LaunchIDEXT";
inline constexpr char kGlLaunchSizeEXT[]               = "gl_LaunchSizeEXT";
inline constexpr char kGlLocalInvocationID[]           = "gl_LocalInvocationID";
inline constexpr char kGlLocalInvocationIndex[]        = "gl_LocalInvocationIndex";
inline constexpr char kGlMeshVerticesEXT[]             = "gl_MeshVerticesEXT";
inline constexpr char kGlNumWorkGroups[]               = "gl_NumWorkGroups";
inline constexpr char kGlOut[]                         = "gl_out";
inline constexpr char kGlPointCoord[]                  = "gl_PointCoord";
inline constexpr char kGlPointSize[]                   = "gl_PointSize";
inline constexpr char kGlPosition[]                    = "gl_Position";
inline constexpr char kGlPrimitiveLineIndicesEXT[]     = "gl_PrimitiveLineIndicesEXT";
inline constexpr char kGlPrimitivePointIndicesEXT[]    = "gl_PrimitivePointIndicesEXT";
inline constexpr char kGlPrimitiveTriangleIndicesEXT[] = "gl_PrimitiveTriangleIndicesEXT";
inline constexpr char kGlRayTmaxEXT[]                  = "gl_RayTmaxEXT";
inline constexpr char kGlRayTminEXT[]                  = "gl_RayTminEXT";
inline constexpr char kGlTessCoord[]                   = "gl_TessCoord";
inline constexpr char kGlTessLevelInner[]              = "gl_TessLevelInner";
inline constexpr char kGlTessLevelOuter[]              = "gl_TessLevelOuter";
inline constexpr char kGlVertexID[]                    = "gl_VertexID";
inline constexpr char kGlVertexIndex[]                 = "gl_VertexIndex";
inline constexpr char kGlWorkGroupID[]                 = "gl_WorkGroupID";
inline constexpr char kGlWorldRayDirectionEXT[]        = "gl_WorldRayDirectionEXT";
inline constexpr char kGlWorldRayOriginEXT[]           = "gl_WorldRayOriginEXT";

/**
 * @brief Native interfaces, semantics and resource bindings.
 */
inline constexpr char kBeginAttribute[]      = " [[";
inline constexpr char kBeginInput[]          = "struct XosInput {\n";
inline constexpr char kBeginOutput[]         = "struct XosOutput {\n";
inline constexpr char kBufferRegister[]      = " : register(u";
inline constexpr char kBufferVariable[]      = "> v";
inline constexpr char kCastInt[]             = "int(";
inline constexpr char kDevice[]              = "device ";
inline constexpr char kEndAttribute[]        = "]]";
inline constexpr char kEndMetalIndex[]       = ")]]";
inline constexpr char kEndStruct[]           = "};\n\n";
inline constexpr char kFlatAttribute[]       = "), flat]]";
inline constexpr char kFragmentColor[]       = "xosFragColor";
inline constexpr char kGlPrefix[]            = "gl_";
inline constexpr char kHlslColor[]           = "SV_Target0";
inline constexpr char kHlslDepth[]           = "SV_Depth";
inline constexpr char kHlslDispatchID[]      = "SV_DispatchThreadID";
inline constexpr char kHlslFrontFacing[]     = "SV_IsFrontFace";
inline constexpr char kHlslGroupID[]         = "SV_GroupID";
inline constexpr char kHlslGroupIndex[]      = "SV_GroupIndex";
inline constexpr char kHlslInstanceID[]      = "SV_InstanceID";
inline constexpr char kHlslPosition[]        = "SV_Position";
inline constexpr char kHlslSampler[]         = ");\nSamplerState v";
inline constexpr char kHlslStageInput[]      = "XosInput xosIn";
inline constexpr char kHlslTarget[]          = " : SV_Target";
inline constexpr char kHlslTexCoord[]        = " : TEXCOORD";
inline constexpr char kHlslTexture[]         = "Texture2D<float4> v";
inline constexpr char kHlslThreadID[]        = "SV_GroupThreadID";
inline constexpr char kHlslVertexID[]        = "SV_VertexID";
inline constexpr char kInputMember[]         = "xosIn.";
inline constexpr char kMetalAttribute[]      = " [[attribute(";
inline constexpr char kMetalBufferIndex[]    = " [[buffer(";
inline constexpr char kMetalColor[]          = "color(0)";
inline constexpr char kMetalColorLocation[]  = " [[color(";
inline constexpr char kMetalDepth[]          = "depth(any)";
inline constexpr char kMetalFrontFacing[]    = "front_facing";
inline constexpr char kMetalGridPosition[]   = "thread_position_in_grid";
inline constexpr char kMetalGroupPosition[]  = "threadgroup_position_in_grid";
inline constexpr char kMetalInstanceID[]     = "instance_id";
inline constexpr char kMetalPosition[]       = "position";
inline constexpr char kMetalSampler[]        = ")]], sampler v";
inline constexpr char kMetalSamplerIndex[]   = "_sampler [[sampler(";
inline constexpr char kMetalStageInput[]     = "XosInput xosIn [[stage_in]]";
inline constexpr char kMetalTexture[]        = "texture2d<float> v";
inline constexpr char kMetalTextureIndex[]   = " [[texture(";
inline constexpr char kMetalThreadIndex[]    = "thread_index_in_threadgroup";
inline constexpr char kMetalThreadPosition[] = "thread_position_in_threadgroup";
inline constexpr char kMetalUserLocation[]   = " [[user(locn";
inline constexpr char kMetalVertexID[]       = "vertex_id";
inline constexpr char kNativeParameter[]     = " xos";
inline constexpr char kNativePrefix[]        = "xos";
inline constexpr char kNoInterpolation[]     = "nointerpolation ";
inline constexpr char kOutputMember[]        = "xosOut.";
inline constexpr char kPointerVariable[]     = "* v";
inline constexpr char kSamplerRegister[]     = "_sampler : register(s";
inline constexpr char kStructuredBuffer[]    = "RWStructuredBuffer<";
inline constexpr char kTextureRegister[]     = " : register(t";
inline constexpr char kVariable[]            = " v";

/**
 * @brief Types, components and scalar values.
 */
inline constexpr char kBool[]           = "bool";
inline constexpr char kBoolVector[]     = "bvec";
inline constexpr char kComponents[]     = "xyzw";
inline constexpr char kDecimalMarkers[] = ".eE";
inline constexpr char kDecimalSuffix[]  = ".0";
inline constexpr char kFalse[]          = "false";
inline constexpr char kFloat[]          = "float";
inline constexpr char kInt[]            = "int";
inline constexpr char kIntVector[]      = "ivec";
inline constexpr char kMatrix[]         = "mat";
inline constexpr char kMinInt[]         = "(-2147483647 - 1)";
inline constexpr char kSampler2D[]      = "sampler2D";
inline constexpr char kTrue[]           = "true";
inline constexpr char kUint[]           = "uint";
inline constexpr char kUintVector[]     = "uvec";
inline constexpr char kVector[]         = "vec";
inline constexpr char kVoid[]           = "void";

/**
 * @brief Intrinsic functions.
 */
inline constexpr char kAbs[]                   = "abs";
inline constexpr char kAcos[]                  = "acos";
inline constexpr char kAll[]                   = "all";
inline constexpr char kAny[]                   = "any";
inline constexpr char kAsin[]                  = "asin";
inline constexpr char kAtan[]                  = "atan";
inline constexpr char kAtan2[]                 = "atan2";
inline constexpr char kBarrier[]               = "barrier";
inline constexpr char kCeil[]                  = "ceil";
inline constexpr char kClamp[]                 = "clamp";
inline constexpr char kCos[]                   = "cos";
inline constexpr char kCross[]                 = "cross";
inline constexpr char kDFdx[]                  = "dFdx";
inline constexpr char kDFdy[]                  = "dFdy";
inline constexpr char kDdx[]                   = "ddx";
inline constexpr char kDdy[]                   = "ddy";
inline constexpr char kDegrees[]               = "degrees";
inline constexpr char kDeterminant[]           = "determinant";
inline constexpr char kDistance[]              = "distance";
inline constexpr char kDot[]                   = "dot";
inline constexpr char kEmitMeshTasksEXT[]      = "EmitMeshTasksEXT";
inline constexpr char kEmitVertex[]            = "EmitVertex";
inline constexpr char kEndPrimitive[]          = "EndPrimitive";
inline constexpr char kExecuteCallableEXT[]    = "executeCallableEXT";
inline constexpr char kExp[]                   = "exp";
inline constexpr char kExp2[]                  = "exp2";
inline constexpr char kFaceforward[]           = "faceforward";
inline constexpr char kFloor[]                 = "floor";
inline constexpr char kFrac[]                  = "frac";
inline constexpr char kFract[]                 = "fract";
inline constexpr char kFwidth[]                = "fwidth";
inline constexpr char kInverse[]               = "inverse";
inline constexpr char kInversesqrt[]           = "inversesqrt";
inline constexpr char kIsinf[]                 = "isinf";
inline constexpr char kIsnan[]                 = "isnan";
inline constexpr char kLength[]                = "length";
inline constexpr char kLerp[]                  = "lerp";
inline constexpr char kLog[]                   = "log";
inline constexpr char kLog2[]                  = "log2";
inline constexpr char kMax[]                   = "max";
inline constexpr char kMetalDfdx[]             = "dfdx";
inline constexpr char kMetalDfdy[]             = "dfdy";
inline constexpr char kMin[]                   = "min";
inline constexpr char kMix[]                   = "mix";
inline constexpr char kMul[]                   = "mul";
inline constexpr char kNormalize[]             = "normalize";
inline constexpr char kPow[]                   = "pow";
inline constexpr char kRadians[]               = "radians";
inline constexpr char kReflect[]               = "reflect";
inline constexpr char kRefract[]               = "refract";
inline constexpr char kReportIntersectionEXT[] = "reportIntersectionEXT";
inline constexpr char kRound[]                 = "round";
inline constexpr char kRsqrt[]                 = "rsqrt";
inline constexpr char kSetMeshOutputsEXT[]     = "SetMeshOutputsEXT";
inline constexpr char kSign[]                  = "sign";
inline constexpr char kBitCount[]              = "bitCount";
inline constexpr char kBitfieldReverse[]       = "bitfieldReverse";
inline constexpr char kHlslCountBits[]         = "countbits";
inline constexpr char kMetalCountBits[]        = "popcount";
inline constexpr char kHlslReverseBits[]       = "reversebits";
inline constexpr char kMetalReverseBits[]      = "reverse_bits";
inline constexpr char kFloatBitsToUint[]       = "floatBitsToUint";
inline constexpr char kFloatBitsToInt[]        = "floatBitsToInt";
inline constexpr char kUintBitsToFloat[]       = "uintBitsToFloat";
inline constexpr char kIntBitsToFloat[]        = "intBitsToFloat";
inline constexpr char kHlslAsUint[]            = "asuint";
inline constexpr char kHlslAsInt[]             = "asint";
inline constexpr char kHlslAsFloat[]           = "asfloat";
inline constexpr char kMetalAsType[]           = "as_type<";
inline constexpr char kPackUnorm4x8[]          = "packUnorm4x8";
inline constexpr char kUnpackUnorm4x8[]        = "unpackUnorm4x8";
inline constexpr char kSin[]                   = "sin";
inline constexpr char kSmoothstep[]            = "smoothstep";
inline constexpr char kSqrt[]                  = "sqrt";
inline constexpr char kStep[]                  = "step";
inline constexpr char kTan[]                   = "tan";
inline constexpr char kTexelFetch[]            = "texelFetch";
inline constexpr char kTexture[]               = "texture";
inline constexpr char kTexture2D[]             = "texture2D";
inline constexpr char kTextureLod[]            = "textureLod";
inline constexpr char kTextureSize[]           = "textureSize";
inline constexpr char kTraceRayEXT[]           = "traceRayEXT";
inline constexpr char kTranspose[]             = "transpose";
inline constexpr char kTrunc[]                 = "trunc";

/**
 * @brief Expressions, statements and entry points.
 */
inline constexpr char kBeginConditionalLoop[] = "for (bool ";
inline constexpr char kBreak[]                = "break";
inline constexpr char kBreakUnless[]          = "if (!(";
inline constexpr char kConditional[]          = "xosConditional";
inline constexpr char kContinue[]             = "continue";
inline constexpr char kDeclareOutput[]        = "    XosOutput xosOut;\n";
inline constexpr char kDiscard[]              = "discard";
inline constexpr char kDo[]                   = "do {\n";
inline constexpr char kElse[]                 = " else {\n";
inline constexpr char kEndBreakUnless[]       = ")) { break; }\n";
inline constexpr char kEndHlslWorkgroup[]     = ")]\n";
inline constexpr char kEndMetalWorkgroup[]    = ") */\n";
inline constexpr char kEntry[]                = "main(";
inline constexpr char kFirstIteration[]       = "xosFirst";
inline constexpr char kFor[]                  = "for (; ";
inline constexpr char kFragment[]             = "fragment ";
inline constexpr char kHlslSample[]           = ".Sample(";
inline constexpr char kHlslWorkgroup[]        = "[numthreads(";
inline constexpr char kIf[]                   = "if (";
inline constexpr char kIfNot[]                = "if (!";
inline constexpr char kInOut[]                = "inout ";
inline constexpr char kInitialIteration[]     = " = true; ; ";
inline constexpr char kKernel[]               = "kernel ";
inline constexpr char kMain[]                 = "main";
inline constexpr char kMetalDiscard[]         = "discard_fragment()";
inline constexpr char kMetalEntry[]           = "main0(";
inline constexpr char kMetalSample[]          = ".sample(";
inline constexpr char kMetalWorkgroup[]       = "/* threads_per_threadgroup(";
inline constexpr char kNextIteration[]        = " = false) {\n";
inline constexpr char kOutputType[]           = "XosOutput ";
inline constexpr char kOutputValue[]          = " xosOut";
inline constexpr char kReturn[]               = "return";
inline constexpr char kReturnOutput[]         = "    return xosOut;\n";
inline constexpr char kSamplerArgument[]      = "_sampler, ";
inline constexpr char kVertex[]               = "vertex ";
inline constexpr char kVoidReturn[]           = "void ";
inline constexpr char kWhile[]                = " while (";

/**
 * @brief Operators.
 */
inline constexpr char kAdd[]              = "+";
inline constexpr char kAddAssign[]        = "+=";
inline constexpr char kAndAssign[]        = "&=";
inline constexpr char kBitAnd[]           = "&";
inline constexpr char kBitOr[]            = "|";
inline constexpr char kBitXor[]           = "^";
inline constexpr char kComma[]            = ",";
inline constexpr char kDecrement[]        = "--";
inline constexpr char kDivide[]           = "/";
inline constexpr char kDivideAssign[]     = "/=";
inline constexpr char kEqual[]            = "==";
inline constexpr char kEqualSign[]        = "=";
inline constexpr char kGreater[]          = ">";
inline constexpr char kGreaterEqual[]     = ">=";
inline constexpr char kIncrement[]        = "++";
inline constexpr char kLess[]             = "<";
inline constexpr char kLessEqual[]        = "<=";
inline constexpr char kLogicalAnd[]       = "&&";
inline constexpr char kLogicalOr[]        = "||";
inline constexpr char kMultiply[]         = "*";
inline constexpr char kMultiplyAssign[]   = "*=";
inline constexpr char kNegate[]           = "- ";
inline constexpr char kNotEqual[]         = "!=";
inline constexpr char kOrAssign[]         = "|=";
inline constexpr char kRemainder[]        = "%";
inline constexpr char kRemainderAssign[]  = "%=";
inline constexpr char kShiftLeft[]        = "<<";
inline constexpr char kShiftLeftAssign[]  = "<<=";
inline constexpr char kShiftRight[]       = ">>";
inline constexpr char kShiftRightAssign[] = ">>=";
inline constexpr char kSubtract[]         = "-";
inline constexpr char kSubtractAssign[]   = "-=";
inline constexpr char kXorAssign[]        = "^=";

/**
 * @brief Host language identifiers, delimiters and statements.
 */
inline constexpr char kBeginSubscript[]     = ")[";
inline constexpr char kBlank[]              = " ";
inline constexpr char kBlankLine[]          = "\n\n";
inline constexpr char kBreakStatement[]     = "break;\n";
inline constexpr char kCase[]               = "case ";
inline constexpr char kCaseLabel[]          = ":\n";
inline constexpr char kComplementOperator[] = "~";
inline constexpr char kContinueStatement[]  = "continue;\n";
inline constexpr char kDefaultLabel[]       = "default:\n";
inline constexpr char kDoBody[]             = "do ";
inline constexpr char kDoubleCloseParen[]   = "))";
inline constexpr char kDoubleIndent[]       = "        ";
inline constexpr char kDoubleQuoteText[]    = "\"";
inline constexpr char kElseBody[]           = " else ";
inline constexpr char kEmptyInitializer[]   = "{}";
inline constexpr char kEndBoolTest[]        = ")) ";
inline constexpr char kEndLambdaArgument[]  = "; }, ";
inline constexpr char kFunctionName[]       = "glsl_f";
inline constexpr char kHexDigits[]          = "0123456789abcdef";
inline constexpr char kHexEscape[]          = "\\x";
inline constexpr char kIfBool[]             = "if (static_cast<bool>(";
inline constexpr char kInterfacePrefix[]    = "glsl_";
inline constexpr char kLeftBracket[]        = "[";
inline constexpr char kLeftOperand[]        = "a";
inline constexpr char kLeftParen[]          = "(";
inline constexpr char kMod[]                = "mod";
inline constexpr char kNegativeVariable[]   = "glsl_vn";
inline constexpr char kNotOperator[]        = "!";
inline constexpr char kOne[]                = "1";
inline constexpr char kReturnValue[]        = "return ";
inline constexpr char kReturnVoid[]         = "return;\n";
inline constexpr char kRightBrace[]         = "}";
inline constexpr char kRightBracket[]       = "]";
inline constexpr char kRightOperand[]       = "b";
inline constexpr char kRightParen[]         = ")";
inline constexpr char kStrictEqual[]        = "===";
inline constexpr char kStrictNotEqual[]     = "!==";
inline constexpr char kSwitch[]             = "switch (";
inline constexpr char kVariableName[]       = "glsl_v";
inline constexpr char kZero[]               = "0";
inline constexpr char kZeroArgument[]       = ", 0)";

/**
 * @brief Native C++ types, statements and runtime calls.
 */
inline constexpr char kArithmeticShift[]   = "detail::right(";
inline constexpr char kArrayLengthCast[]   = "static_cast<std::int32_t>((";
inline constexpr char kArrayType[]         = "std::array<";
inline constexpr char kBeginInputs[]       = "struct Inputs {\n";
inline constexpr char kBeginLaneLambda[]   = ">([](auto... components) { return ";
inline constexpr char kBeginOutputs[]      = "struct Outputs {\n";
inline constexpr char kBeginShader[]       = "struct Shader {\n";
inline constexpr char kBeginTemplateCall[] = ">(";
inline constexpr char kBindInput[]         = " = inputs.";
inline constexpr char kBodyLambda[]        = "        auto glsl_body = [&]() -> ";
inline constexpr char kCatchDiscard[] =
    "(); } catch (const detail::Discard&) {\n            result.discarded = true;\n            "
    "return result;\n        }\n";
inline constexpr char kDetailPrefix[]    = "detail::";
inline constexpr char kDiscardLeft[]     = "(static_cast<void>(";
inline constexpr char kDotProduct[]      = "detail::dot(";
inline constexpr char kDouble[]          = "double";
inline constexpr char kEndArrayLength[]  = ").size())";
inline constexpr char kEndCastArgument[] = "), ";
inline constexpr char kEndLambda[]       = "; }";
inline constexpr char kEndLaneLambda[]   = "(components...); }, ";
inline constexpr char kEndMethod[]       = "    }";
inline constexpr char kInfinity[]        = ">::infinity()";
inline constexpr char kInt32[]           = "std::int32_t";
inline constexpr char kInt32Cast[]       = "static_cast<std::int32_t>(";
inline constexpr char kInvokeBody[]      = "        Result result;\n        try { ";
inline constexpr char kInvokeSignature[] =
    "    Result Invoke([[maybe_unused]] const Inputs& inputs) {\n";
inline constexpr char kInvokeVoid[]      = "        glsl_body();\n";
inline constexpr char kLeftBrace[]       = "{";
inline constexpr char kLongLongSuffix[]  = "LL)";
inline constexpr char kMakeMatrix[]      = "detail::matrix<";
inline constexpr char kMakeScalar[]      = "detail::scalar<";
inline constexpr char kMakeVector[]      = "detail::vector<";
inline constexpr char kMapLanes[]        = "detail::lanes<";
inline constexpr char kMatrixProduct[]   = "detail::mm(";
inline constexpr char kMatrixVector[]    = "detail::mv(";
inline constexpr char kMaybeUnused[]     = "[[maybe_unused]] ";
inline constexpr char kNormalizeVector[] = "detail::normalize(";
inline constexpr char kNumericLimits[]   = "std::numeric_limits<";
inline constexpr char kPostfix[]         = ", true)";
inline constexpr char kPreviousValue[]   = "previous";
inline constexpr char kPublishOutput[]   = "        result.outputs.";
inline constexpr char kQuietNaN[]        = ">::quiet_NaN()";
inline constexpr char kReferenceName[]   = "glsl_ref_";
inline constexpr char kReferenceType[]   = "& ";
inline constexpr char kResultRecord[] =
    "struct Result {\n    Outputs outputs{};\n    bool discarded = false;\n};\n\n";
inline constexpr char kReturnResult[] = "        return glsl_result;\n";
inline constexpr char kRunShader[] =
    "        return result;\n    }\n};\n\ninline Result Run(const Inputs& inputs = {}) {\n    "
    "return Shader{}.Invoke(inputs);\n}\n\n}\n";
inline constexpr char kSaveResult[]       = "        auto glsl_result = glsl_body();\n";
inline constexpr char kStaticCast[]       = "static_cast<";
inline constexpr char kStdAbs[]           = "std::abs(";
inline constexpr char kStdPrefix[]        = "std::";
inline constexpr char kSwizzle[]          = "detail::swizzle<";
inline constexpr char kThrowDiscard[]     = "throw detail::Discard{};\n";
inline constexpr char kTupleGet[]         = "std::get<";
inline constexpr char kTupleType[]        = "std::tuple<";
inline constexpr char kUint32[]           = "std::uint32_t";
inline constexpr char kUint32Literal[]    = "std::uint32_t{";
inline constexpr char kUint32Suffix[]     = "u}";
inline constexpr char kUnsignedArgument[] = ", static_cast<std::uint32_t>(";
inline constexpr char kUnsignedOperand[]  = " static_cast<std::uint32_t>(";
inline constexpr char kUpdate[]           = "detail::update(";
inline constexpr char kUpdateLambda[]     = "[&]([[maybe_unused]] const auto& previous) { return ";
inline constexpr char kValueInitialize[]  = "{};\n";
inline constexpr char kVectorLength[]     = "detail::length(";
inline constexpr char kVectorMatrix[]     = "detail::vm(";
inline constexpr char kWrappedInt32[]     = "detail::i32(static_cast<std::uint32_t>(";
inline constexpr char kWrappedNegate[]    = "detail::i32(0u - static_cast<std::uint32_t>(";
inline constexpr char kWriteSwizzle[]     = "detail::writeSwizzle<";
inline constexpr char kZipBinary[]        = "detail::zip([](auto a, auto b) { return ";
inline constexpr char kZipUnary[]         = "detail::zip([](auto a, int) { return ";

/**
 * @brief JavaScript runtime calls and expression fragments.
 */
inline constexpr char kJsAbs[]           = "Math.abs(";
inline constexpr char kJsApply[]         = " })(";
inline constexpr char kJsApplySwizzle[]  = "); })(";
inline constexpr char kJsArrayArgument[] = ", [";
inline constexpr char kJsBool[]          = "\"b\"";
inline constexpr char kJsCast[]          = "$cast(";
inline constexpr char kJsCatchDiscard[] =
    "(); } catch ($error) {\n        if ($error === $discard) { return {outputs: $outputs, "
    "discarded: true}; }\n        throw $error;\n    }\n";
inline constexpr char kJsClosure[]          = "(function () { ";
inline constexpr char kJsConstruct[]        = "$construct(";
inline constexpr char kJsCopy[]             = "$copy(";
inline constexpr char kJsCopyArray[]        = "$copy([";
inline constexpr char kJsDiscard[]          = "throw $discard;\n";
inline constexpr char kJsDotArgument[]      = ", $dot(";
inline constexpr char kJsDouble[]           = "\"d\"";
inline constexpr char kJsElementReference[] = "$elementRef(";
inline constexpr char kJsEndArrayCall[]     = "])";
inline constexpr char kJsEndHost[]          = "]))";
inline constexpr char kJsEndSetter[]        = " = $copy($value); }]";
inline constexpr char kJsEndUnary[]         = "a); }, ";
inline constexpr char kJsEqual[]            = "$eq(";
inline constexpr char kJsFloat[]            = "\"f\"";
inline constexpr char kJsFloatCast[]        = "$f32(";
inline constexpr char kJsFunction[]         = "    function ";
inline constexpr char kJsFunctionBody[]     = "        function $body() ";
inline constexpr char kJsGetter[]           = "[function () { return ";
inline constexpr char kJsGlobal[]           = "    var ";
inline constexpr char kJsHeader[]        = "(function ($bindings, $hooks) {\n    \"use strict\";\n";
inline constexpr char kJsHostArgument[]  = ", $host(";
inline constexpr char kJsIndexAssign[]   = "] = ";
inline constexpr char kJsIndexUpdate[]   = "(function ($base, $index) { ";
inline constexpr char kJsIndexedValue[]  = "$base[$index]";
inline constexpr char kJsInfinity[]      = "Infinity";
inline constexpr char kJsInput[]         = "$input(";
inline constexpr char kJsInt[]           = "\"i\"";
inline constexpr char kJsInvoke[]        = "    var $outputs = Object.create(null);\n    try { ";
inline constexpr char kJsInvokeClosure[] = " })()";
inline constexpr char kJsLength[]        = "$length(";
inline constexpr char kJsLengthProperty[]   = ").length";
inline constexpr char kJsLocal[]            = "        var ";
inline constexpr char kJsMapBinary[]        = "$map(function (a, b) { return ";
inline constexpr char kJsMapLanes[]         = "$lanes(";
inline constexpr char kJsMapUnary[]         = "$map(function (a) { return $scalar(";
inline constexpr char kJsMath[]             = "Math.";
inline constexpr char kJsMatrixProduct[]    = "$mm";
inline constexpr char kJsMatrixVector[]     = "$mv";
inline constexpr char kJsMultiply[]         = "$imul(";
inline constexpr char kJsNaN[]              = "NaN";
inline constexpr char kJsNegativeInfinity[] = "(-Infinity)";
inline constexpr char kJsNestedArray[]      = ", $zeroArray(";
inline constexpr char kJsNormalize[]        = "$normalize(";
inline constexpr char kJsNotEqual[]         = "!$eq(";
inline constexpr char kJsNull[]             = "null";
inline constexpr char kJsOutput[]           = "    $outputs[";
inline constexpr char kJsPrefix[]           = "$";
inline constexpr char kJsPrevious[]         = "$previous";
inline constexpr char kJsReadReference[]    = "[0]())";
inline constexpr char kJsReadSwizzle[]      = "$swizzle($base, ";
inline constexpr char kJsReference[]        = "$ref_";
inline constexpr char kJsReturnExpression[] = "return (";
inline constexpr char kJsReturnOutputs[] =
    "    return {outputs: $outputs, discarded: false};\n})\n";
inline constexpr char kJsReturnPrevious[]   = "; return $previous;";
inline constexpr char kJsReturnResult[]     = "        return $result;\n    }";
inline constexpr char kJsSavePrevious[]     = "var $previous = ";
inline constexpr char kJsSaveResult[]       = "\n        var $result = $body();\n";
inline constexpr char kJsScalar[]           = "$scalar(";
inline constexpr char kJsSetter[]           = "; }, function ($value) { ";
inline constexpr char kJsSwizzle[]          = "$swizzle(";
inline constexpr char kJsSwizzleReference[] = "$swizzleRef(";
inline constexpr char kJsUint[]             = "\"u\"";
inline constexpr char kJsUnsignedShift[]    = ">>>";
inline constexpr char kJsVar[]              = "var ";
inline constexpr char kJsVectorMatrix[]     = "$vm";
inline constexpr char kJsWriteReference[]   = "[1](";
inline constexpr char kJsWriteSwizzle[]     = "(function ($base) { return $writeSwizzle($base, ";
inline constexpr char kJsZeroArray[]        = "$zeroArray(";
inline constexpr char kJsZeroFill[]         = ", 0))";

}

namespace XOS::Glsl::Detail::Message {

/**
 * @brief Failure for duplicate or stage-incompatible primitive layouts.
 */
inline constexpr char kConflictingPrimitive[] = "Conflicting or incompatible input primitive modes";

/**
 * @brief Failure messages shared by validation and lowering.
 */
inline constexpr char kAddressableValue[]    = "Expected an addressable variable or indexed member";
inline constexpr char kAggregateComparison[] = "Unsupported aggregate comparison";
inline constexpr char kAggregateExpression[] = "Unsupported aggregate expression";
inline constexpr char kAggregateMember[]     = "Missing aggregate member";
inline constexpr char kArgument[]            = "Missing argument";
inline constexpr char kArraySize[]           = "Expected a fixed array size";
inline constexpr char kArrayValue[]          = "Unsupported or oversized buffer aggregate transfer";
inline constexpr char kBinaryOperator[]      = "Unsupported binary operator";
inline constexpr char kBitwiseVersion[]      = "Bitwise operation requires a newer version";
inline constexpr char kBlockInstance[]       = "An interface block needs an instance name";
inline constexpr char kBlockMember[]         = "Unresolved block member";
inline constexpr char kBlockOffset[] = "Expected a physical block member with a resolved offset";
inline constexpr char kBooleanMix[]  = "Boolean mix needs an explicit select";
inline constexpr char kBranch[]      = "Unsupported branch";
inline constexpr char kBranchPlacement[] =
    "Missing statement boundary for a sequenced HLSL expression";
inline constexpr char kBranchStatement[]        = "Unsupported branch statement";
inline constexpr char kBufferLayout[]           = "Unsupported buffer block layout";
inline constexpr char kBuiltin[]                = "Unsupported builtin '";
inline constexpr char kBuiltinOverload[]        = "Unsupported builtin overload '";
inline constexpr char kBuiltinVersion[]         = "Builtin requires a newer GLSL version";
inline constexpr char kCaseValue[]              = "Expected a folded case value";
inline constexpr char kCombinedSampler[]        = "Unsupported sampler or image shape";
inline constexpr char kImageFormat[]            = "Expected a matching storage image format";
inline constexpr char kComponent[]              = "Invalid vector component";
inline constexpr char kConstantData[]           = "Excess constant data";
inline constexpr char kConstantDimensions[]     = "Unsupported folded array dimensions";
inline constexpr char kConstantRepresentation[] = "Unsupported folded constant representation";
inline constexpr char kConstantShape[]          = "Constant shape mismatch";
inline constexpr char kConstructorArity[]       = "Incomplete constructor";
inline constexpr char kConstructorOperand[]     = "Missing constructor operand";
inline constexpr char kDeclaredSymbol[]         = "Missing declared symbol";
inline constexpr char kDerivativeVersion[]      = "Derivatives require ESSL 300 or an extension";
inline constexpr char kDescriptorBinding[]      = "Missing descriptor binding";
inline constexpr char kDescriptorSet[]          = "OpenGL cannot preserve descriptor sets";
inline constexpr char kEntryPoint[]             = "Missing entry point";
inline constexpr char kEsInterpolation[]        = "noperspective requires an extension in ES";
inline constexpr char kExecutionLayout[]        = "Unsupported execution layout";
inline constexpr char kExpression[]             = "Unsupported expression";
inline constexpr char kExpressionGroup[]        = "Unsupported expression group";
inline constexpr char kFieldType[]              = "Missing field type";
inline constexpr char kFiniteValue[]            = "Nonfinite constant has no portable spelling";
inline constexpr char kFloatMatrix[]            = "Expected a float matrix";
inline constexpr char kBuiltinArguments[]       = "Expected matching builtin argument types";
inline constexpr char kFoldedAggregate[]        = "Unsupported folded aggregate";
inline constexpr char kFragmentDepth[]          = "Fragment depth needs ESSL 300 or later";
inline constexpr char kFragmentSampler[]        = "Expected a fragment entry sampler";
inline constexpr char kFunctionBody[]           = "Missing function body";
inline constexpr char kFunctionDefinition[]     = "Missing function definition for ";
inline constexpr char kGlobalDeclaration[]      = "Unsupported global declaration";
inline constexpr char kGlobalStorage[]          = "Unsupported native global storage";
inline constexpr char kGlslAggregate[]          = "Unsupported GLSL aggregate declaration";
inline constexpr char kGlslStage[] =
    "This OpenGL target does not support the requested shader stage";
inline constexpr char kGlslVersion[] = "Invalid GLSL version for this profile";
inline constexpr char kHelperStageAccess[] =
    "Pass stage values to native helper functions as parameters";
inline constexpr char kInputPrimitive[]    = "Missing input primitive";
inline constexpr char kDefinitionSize[]    = "SPIR-V declaration section exceeds 32-bit indexing";
inline constexpr char kInstructionLength[] = "SPIR-V instruction exceeds 65535 words";
inline constexpr char kIntegerLiteral[]    = "Expected a nonnegative integer literal";
inline constexpr char kAtomicCounterBarrier[] = "Vulkan does not support atomic counter barriers";
inline constexpr char kTransformFeedback[] = "Unsupported or conflicting transform feedback layout";
inline constexpr char kInterfaceDecoration[] = "Unsupported interface decoration";
inline constexpr char kInterfaceQualifier[] =
    "Unsupported interface qualifier or built-in redeclaration";
inline constexpr char kLayoutName[]  = "Invalid layout name";
inline constexpr char kLegacyColor[] = "Legacy fragments require one vec4 color at location zero";
inline constexpr char kLegacyInterface[]      = "Legacy interfaces require floating-point values";
inline constexpr char kLegacyInterpolation[]  = "Unsupported legacy interpolation";
inline constexpr char kLiteral[]              = "Missing literal";
inline constexpr char kLiteralType[]          = "Unsupported literal type";
inline constexpr char kLiteralWorkgroupSize[] = "Expected a literal workgroup size";
inline constexpr char kLocalSymbol[]          = "Expected a named parameter or local variable";
inline constexpr char kLoopTarget[]           = "Missing loop target";
inline constexpr char kMatrixAddress[]        = "Dynamic matrix index requires an address";
inline constexpr char kMatrixColumn[]         = "Column access requires transposition in HLSL";
inline constexpr char kMatrixConstruction[] = "Matrix construction needs target-specific ordering";
inline constexpr char kMatrixOperation[]    = "Unsupported matrix operation";
inline constexpr char kMatrixResize[]       = "Unsupported matrix resize";
inline constexpr char kMatrixType[]         = "Unsupported matrix type";
inline constexpr char kMemoryQualifier[]    = "Unsupported native memory qualification";
inline constexpr char kMetalOutputParameter[] =
    "Metal output parameters require copy-in and copy-out";
inline constexpr char kMissingComponent[]      = "Missing vector component";
inline constexpr char kMissingLayoutName[]     = "Expected a layout name";
inline constexpr char kNamedResource[]         = "Expected a named native resource";
inline constexpr char kNativeBinding[]         = "Expected a binding in descriptor set zero";
inline constexpr char kNativeBuiltin[]         = "Unsupported native builtin '";
inline constexpr char kNativeExecutionLayout[] = "Unsupported native execution layout";
inline constexpr char kNativeRuntimeArray[]    = "Expected a single std430 scalar runtime array";
inline constexpr char kNativeStage[] =
    "This source target currently supports vertex, fragment and compute stages";
inline constexpr char kNumericBuffer[] = "Expected a 32-bit numeric buffer";
inline constexpr char kNumericShape[]  = "Unsupported numeric shape";
inline constexpr char kSpirvVersion[] =
    "Incompatible SPIR-V version for the requested Vulkan client or shader stage";
inline constexpr char kSubgroupVersion[] = "Subgroup inputs require SPIR-V 1.3 or later";
inline constexpr char kNumericType[]     = "Unsupported numeric component type";
inline constexpr char kOperand[]         = "Missing AST operand";
inline constexpr char kOperatorVersion[] = "Unsupported operator for this version";
inline constexpr char kOutputPrimitive[] = "Missing output primitive";
inline constexpr char kPerVertexMember[] = "Only Position is supported in implicit vertex blocks";
inline constexpr char kPerVertexSize[]   = "Expected a sized per-vertex interface";
inline constexpr char kPrimitiveCount[]  = "Missing output primitive count";
inline constexpr char kProgram[]         = "Missing shader program";
inline constexpr char kRayArgument[]     = "Missing ray argument";
inline constexpr char kRayDataLocation[] = "Missing ray payload or callable data location";
inline constexpr char kResource[]        = "Unsupported native resource";
inline constexpr char kClientFeature[] =
    "Vulkan-specific feature cannot be preserved in OpenGL GLSL";
inline constexpr char kSelector[]   = "Invalid selector";
inline constexpr char kSourceType[] = "Unsupported type for this source target";
inline constexpr char kSpecializedType[] =
    "Unsupported specialization constant or cooperative type";
inline constexpr char kStage[]         = "Missing shader stage";
inline constexpr char kStageLayout[]   = "Unsupported stage layout";
inline constexpr char kStageLocation[] = "Native stage fields need a simple explicit location";
inline constexpr char kStageStorage[]  = "Expected stage input, output or a descriptor block";
inline constexpr char kStageVariable[] =
    "Expected a numeric stage variable with an explicit location";
inline constexpr char kStageVersion[]         = "Shader stage requires a newer output version";
inline constexpr char kStandaloneQualifier[]  = "Unsupported standalone qualifier";
inline constexpr char kStorageBufferProfile[] = "Unsupported block layout, binding or GLSL version";
inline constexpr char kStorageBufferQualifiers[] = "Cannot preserve storage buffer qualifiers";
inline constexpr char kSwizzle[]                 = "Invalid swizzle";
inline constexpr char kSwizzleBounds[]           = "Swizzle outside vector";
inline constexpr char kSwizzleCount[]            = "Incomplete swizzle mask";
inline constexpr char kSwizzleMask[]             = "Invalid swizzle mask";
inline constexpr char kSystemValue[]             = "Unsupported system value '";
inline constexpr char kSystemValueLimit[]        = "Too many system variables";
inline constexpr char kTextureArguments[]        = "Expected a two-argument 2D texture lookup";
inline constexpr char kTrailingArray[]   = "Expected a fixed array or a trailing runtime array";
inline constexpr char kTypedExpression[] = "Expected a typed expression";
inline constexpr char kUnaryOperation[]  = "Unsupported unary operation";
inline constexpr char kUnaryOperator[]   = "Unsupported unary operator";
inline constexpr char kUnboundVariable[] = "Unsupported or unbound variable '";
inline constexpr char kUnsignedLiteralVersion[] = "Unsigned literals require a newer GLSL version";
inline constexpr char kUnsignedVersion[]        = "Unsigned integers require a newer GLSL version";
inline constexpr char kValueParameter[]   = "Unsupported opaque or block-backed output parameter";
inline constexpr char kVertexBaseOffset[] = "Vulkan vertex indices need a base offset policy";
inline constexpr char kVertexCount[]      = "Missing output vertex count";
inline constexpr char kVertexPosition[]   = "Native vertex output requires gl_Position";
inline constexpr char kVertexVersion[]    = "Vertex system value needs a newer GLSL version";
inline constexpr char kWorkgroupSize[]    = "Invalid workgroup size";

/**
 * @brief Host backend diagnostics.
 */
inline constexpr char kAstOperand[]           = "AST operation is missing an operand or body";
inline constexpr char kAstType[]              = "Expected a typed AST expression";
inline constexpr char kCompiledProgram[]      = "Expected a compiled GLSL program";
inline constexpr char kConstantExcess[]       = "Flattened GLSL constant has excess components";
inline constexpr char kConstantMemberType[]   = "Structure constant member has no type";
inline constexpr char kConstructorArguments[] = "GLSL constructor has no arguments";
inline constexpr char kCxxArrayExtent[]       = "C++ generation requires fixed GLSL array extents";
inline constexpr char kCxxBinaryOperation[]   = "Unsupported C++ binary AST operation ";
inline constexpr char kCxxBuiltin[]           = "Unsupported C++ shader builtin '";
inline constexpr char kCxxConstant[]          = "Constant has no supported C++ representation";
inline constexpr char kCxxControlFlow[]       = "Unsupported C++ shader flow control";
inline constexpr char kCxxExpression[]        = "IR expression has no C++ translation";
inline constexpr char kCxxOutArgument[] =
    "C++ output arguments require an addressable scalar or aggregate";
inline constexpr char kCxxType[]           = "GLSL type has no supported native C++ representation";
inline constexpr char kCxxUnaryOperation[] = "Unsupported C++ unary AST operation ";
inline constexpr char kCxxValueShape[] =
    "Extended GLSL value shape is unsupported by the C++ backend";
inline constexpr char kDeclaratorSymbol[]  = "AST declarator does not contain a symbol";
inline constexpr char kEntrySignature[]    = "Expected one entry point with signature void main()";
inline constexpr char kExtraArguments[]    = "Too many arguments for the resolved GLSL overload";
inline constexpr char kJsArrayExtent[]     = "ES5 generation requires sized GLSL arrays";
inline constexpr char kJsBinaryOperation[] = "Unsupported ES5 binary AST operation ";
inline constexpr char kJsBuiltin[]         = "Unsupported ES5 shader builtin '";
inline constexpr char kJsConstant[]        = "Constant has no lossless ES5 representation";
inline constexpr char kJsControlFlow[]     = "Unsupported ES5 shader flow control";
inline constexpr char kJsDestination[]     = "Unsupported ES5 assignment destination";
inline constexpr char kJsExpression[]      = "IR expression has no ES5 translation";
inline constexpr char kJsOutArgument[]     = "Unsupported ES5 output argument destination";
inline constexpr char kJsScalar[]          = "GLSL scalar type is unsupported by the ES5 backend";
inline constexpr char kJsUnaryOperation[]  = "Unsupported ES5 unary AST operation ";
inline constexpr char kJsValueShape[] =
    "Extended GLSL value shape is unsupported by the ES5 backend";
inline constexpr char kMainDefinition[]     = "Missing shader entry point void main()";
inline constexpr char kMemberIndex[]        = "Expected a folded member index";
inline constexpr char kMemberType[]         = "Structure member has no type";
inline constexpr char kMissingArguments[]   = "Missing arguments for the resolved GLSL overload";
inline constexpr char kMissingInitializer[] = "Executable declaration is missing its initializer";
inline constexpr char kParameterSymbol[]    = "AST parameter is missing its variable symbol";
inline constexpr char kPipelineStorage[] =
    "Shared and shader-storage memory require a pipeline execution model";
inline constexpr char kTranslationUnit[]      = "Expected a GLSL translation unit";
inline constexpr char kTruncatedConstant[]    = "Truncated flattened GLSL constant";
inline constexpr char kUnboundVariableName[]  = "Unbound GLSL variable '";
inline constexpr char kUnresolvedDefinition[] = "Function has no matching definition '";

}

namespace GLSL {

/**
 * @brief Provides typed array and matrix operations used by directly emitted C++.
 */
inline constexpr std::string_view kCxxRuntime = R"CXX(#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <limits>
#include <tuple>
#include <type_traits>
#include <utility>

namespace glsl_generated {
namespace detail {

struct Discard {};

/**
 * @brief Interprets the low 32 bits as a signed GLSL integer.
 */
inline std::int32_t i32(std::uint32_t value) {
    if (value < 0x80000000u) { return static_cast<std::int32_t>(value); }
    return static_cast<std::int32_t>(static_cast<std::int64_t>(value) - 4294967296LL);
}

/**
 * @brief Implements arithmetic right shift without relying on signed C++ shift behavior.
 */
inline std::int32_t right(std::int32_t a, std::uint32_t b) {
    auto bits = static_cast<std::uint32_t>(a);
    return i32(a >= 0 ? bits >> b : ~((~bits) >> b));
}

template <typename T>
struct IsArray : std::false_type {};
template <typename T, std::size_t N>
struct IsArray<std::array<T, N>> : std::true_type {};

/**
 * @brief Lifts a statically selected scalar operation over composite operands.
 */
template <typename Op, typename T, typename U>
auto zip(Op op, const T& a, const U& b) {
    if constexpr (IsArray<T>::value) {
        if constexpr (IsArray<U>::value) {
            std::array<decltype(zip(op, a[0], b[0])), std::tuple_size<T>::value> result{};
            for (std::size_t i = 0; i < result.size(); ++i) { result[i] = zip(op, a[i], b[i]); }
            return result;
        } else {
            std::array<decltype(zip(op, a[0], b)), std::tuple_size<T>::value> result{};
            for (std::size_t i = 0; i < result.size(); ++i) { result[i] = zip(op, a[i], b); }
            return result;
        }
    } else if constexpr (IsArray<U>::value) {
        std::array<decltype(zip(op, a, b[0])), std::tuple_size<U>::value> result{};
        for (std::size_t i = 0; i < result.size(); ++i) { result[i] = zip(op, a, b[i]); }
        return result;
    } else {
        return op(a, b);
    }
}

/**
 * @brief Converts the first component to the requested scalar type.
 */
template <typename T, typename U>
T scalar(const U& value) {
    if constexpr (IsArray<U>::value) { return scalar<T>(value[0]); }
    else { return static_cast<T>(value); }
}

/**
 * @brief Appends constructor arguments in column-major component order.
 */
template <typename T, std::size_t N, typename U>
void flatten(std::array<T, N>& result, std::size_t& count, const U& value) {
    if constexpr (IsArray<U>::value) {
        for (const auto& part : value) { flatten(result, count, part); }
    } else if (count < N) {
        result[count++] = static_cast<T>(value);
    }
}

/**
 * @brief Constructs a fixed-width native vector.
 */
template <typename T, std::size_t N, typename... Args>
auto vector(const Args&... args) {
    std::array<T, N> result{};
    if constexpr (sizeof...(args) == 1 && (!IsArray<Args>::value && ...)) {
        result.fill(static_cast<T>((args, ...)));
    } else {
        std::size_t count = 0;
        (flatten(result, count, args), ...);
    }
    return result;
}

/**
 * @brief Constructs a column-major native matrix.
 */
template <typename T, std::size_t C, std::size_t R, typename... Args>
auto matrix(const Args&... args) {
    std::array<std::array<T, R>, C> result{};
    if constexpr (sizeof...(args) == 1 && (!IsArray<Args>::value && ...)) {
        for (std::size_t i = 0; i < C && i < R; ++i) { result[i][i] = static_cast<T>((args, ...)); }
    } else {
        const auto parts = std::forward_as_tuple(args...);
        using First = std::decay_t<decltype(std::get<0>(parts))>;
        if constexpr (sizeof...(args) == 1 && IsArray<First>::value) {
            const auto& value = std::get<0>(parts);
            using Element = typename First::value_type;
            if constexpr (IsArray<Element>::value) {
                for (std::size_t c = 0; c < C; ++c) {
                    for (std::size_t r = 0; r < R; ++r) {
                        result[c][r] = c < value.size() && r < value[0].size()
                            ? static_cast<T>(value[c][r]) : static_cast<T>(c == r);
                    }
                }
                return result;
            }
        }
        std::array<T, C * R> flat{};
        std::size_t count = 0;
        (flatten(flat, count, args), ...);
        for (std::size_t c = 0; c < C; ++c) {
            for (std::size_t r = 0; r < R; ++r) { result[c][r] = flat[c * R + r]; }
        }
    }
    return result;
}

/**
 * @brief Reads the selected components in template argument order.
 */
template <std::size_t... I, typename T, std::size_t N>
auto swizzle(const std::array<T, N>& value) {
    return std::array<T, sizeof...(I)>{value[I]...};
}

/**
 * @brief Evaluates the incoming value before replacing destination components.
 */
template <std::size_t... I, typename T, std::size_t N, typename Op>
auto writeSwizzle(std::array<T, N>& value, Op op) {
    const auto result = op(swizzle<I...>(value));
    std::size_t i = 0;
    ((value[I] = result[i++]), ...);
    return result;
}

/**
 * @brief Writes a captured lvalue and returns its previous or updated value.
 */
template <typename T, typename Op>
T update(T& target, Op op, bool postfix = false) {
    const T previous = target;
    target = op(previous);
    return postfix ? previous : target;
}

/**
 * @brief Computes the dot product of two native vectors.
 */
template <typename T, std::size_t N>
T dot(const std::array<T, N>& a, const std::array<T, N>& b) {
    T sum = 0;
    for (std::size_t i = 0; i < N; ++i) { sum += a[i] * b[i]; }
    return sum;
}

/**
 * @brief Multiplies a column-major matrix by a vector.
 */
template <typename T, std::size_t C, std::size_t R>
auto mv(const std::array<std::array<T, R>, C>& a, const std::array<T, C>& b) {
    std::array<T, R> result{};
    for (std::size_t c = 0; c < C; ++c) {
        for (std::size_t r = 0; r < R; ++r) { result[r] += a[c][r] * b[c]; }
    }
    return result;
}

/**
 * @brief Multiplies a vector by a column-major matrix.
 */
template <typename T, std::size_t C, std::size_t R>
auto vm(const std::array<T, R>& a, const std::array<std::array<T, R>, C>& b) {
    std::array<T, C> result{};
    for (std::size_t c = 0; c < C; ++c) { result[c] = dot(a, b[c]); }
    return result;
}

/**
 * @brief Multiplies two column-major matrices.
 */
template <typename T, std::size_t C, std::size_t R, std::size_t D>
auto mm(const std::array<std::array<T, R>, C>& a,
        const std::array<std::array<T, C>, D>& b) {
    std::array<std::array<T, R>, D> result{};
    for (std::size_t c = 0; c < D; ++c) { result[c] = mv(a, b[c]); }
    return result;
}

/**
 * @brief Clamps a scalar between the two inclusive bounds.
 */
template <typename T>
T clamp(T x, T lo, T hi) { return std::min(std::max(x, lo), hi); }
/**
 * @brief Evaluates the GLSL threshold function.
 */
template <typename T>
T step(T edge, T x) { return x < edge ? T{0} : T{1}; }
/**
 * @brief Extracts the fractional part of a scalar.
 */
template <typename T>
T fract(T x) { return x - std::floor(x); }
/**
 * @brief Computes the floor-based GLSL remainder.
 */
template <typename T>
T mod(T x, T y) { return x - y * std::floor(x / y); }
/**
 * @brief Evaluates smooth interpolation between two edges.
 */
template <typename T>
T smoothstep(T lo, T hi, T x) {
    const auto t = clamp((x - lo) / (hi - lo), T{0}, T{1});
    return t * t * (T{3} - T{2} * t);
}
/**
 * @brief Computes Euclidean vector length.
 */
template <typename T, std::size_t N>
T length(const std::array<T, N>& a) { return std::sqrt(dot(a, a)); }
/**
 * @brief Scales a scalar or vector to unit length.
 */
template <typename T>
auto normalize(const T& a) {
    if constexpr (IsArray<T>::value) {
        const auto scale = length(a);
        return zip([](auto x, auto y) { return x / y; }, a, scale);
    } else {
        return a / std::abs(a);
    }
}
/**
 * @brief Selects a component or broadcasts a scalar to that position.
 */
template <typename T>
auto lane(const T& a, std::size_t i) {
    if constexpr (IsArray<T>::value) { return a[i]; }
    else { return a; }
}
/**
 * @brief Applies a scalar builtin to every component of a native vector.
 */
template <std::size_t N, typename Op, typename... Args>
auto lanes(Op op, const Args&... args) {
    std::array<decltype(op(lane(args, 0)...)), N> result{};
    for (std::size_t i = 0; i < N; ++i) { result[i] = op(lane(args, i)...); }
    return result;
}

/**
 * @brief Interpolates between two scalar components or uses a Boolean selector.
 */
template <typename T>
T mix(T a, T b, T t) { return a * (T{1} - t) + b * t; }
/**
 * @brief Interpolates between two scalar components or uses a Boolean selector.
 */
template <typename T>
T mix(T a, T b, bool t) { return t ? b : a; }

}
)CXX";

/**
 * @brief Supplies value copying, scalar conversion, lvalues and vector math for emitted code.
 */
inline constexpr std::string_view kJavaScriptRuntime = R"JS(
    var $discard = {};

    /**
     * @brief Copies composite values at GLSL value-semantics boundaries.
     * @param value Shader value or nested array.
     */
    function $copy(value) {
        var i, result;
        if (!Array.isArray(value)) { return value; }
        result = new Array(value.length);
        for (i = 0; i < value.length; ++i) { result[i] = $copy(value[i]); }
        return result;
    }

    /**
     * @brief Initializes independent vector or array elements.
     * @param count Component or element count.
     * @param element Default value to duplicate.
     */
    function $zeroArray(count, element) {
        var i, result = new Array(count);
        for (i = 0; i < count; ++i) { result[i] = $copy(element); }
        return result;
    }

    /**
     * @brief Rounds a number to binary32 with ties to even.
     * @param value JavaScript number to narrow.
     */
    function $f32(value) {
        var magnitude, exponent, quantum, scaled, rounded, fraction;
        if (value === 0 || !isFinite(value)) { return value; }
        magnitude = Math.abs(value);
        if (magnitude >= 3.4028235677973366e38) { return value < 0 ? -Infinity : Infinity; }
        exponent = Math.floor(Math.log(magnitude) / Math.LN2);
        if (Math.pow(2, exponent) > magnitude) { --exponent; }
        if (Math.pow(2, exponent + 1) <= magnitude) { ++exponent; }
        quantum = Math.pow(2, Math.max(-149, exponent - 23));
        scaled = magnitude / quantum;
        rounded = Math.floor(scaled);
        fraction = scaled - rounded;
        if (fraction > 0.5 || (fraction === 0.5 && rounded % 2 !== 0)) { ++rounded; }
        return value < 0 ? -rounded * quantum : rounded * quantum;
    }

    /**
     * @brief Applies the conversion for a resolved GLSL scalar type.
     * @param kind Encoded target scalar type.
     * @param value Number or Boolean to convert.
     */
    function $scalar(kind, value) {
        switch (kind) {
        case "f": return $f32(+value);
        case "d": return +value;
        case "i": return value | 0;
        case "u": return value >>> 0;
        case "b": return !!value;
        default: return value;
        }
    }

    /**
     * @brief Applies a numeric conversion to every component.
     * @param kind Encoded target scalar type.
     * @param value Scalar or composite source.
     */
    function $cast(kind, value) {
        var i, result;
        if (!Array.isArray(value)) { return $scalar(kind, value); }
        result = new Array(value.length);
        for (i = 0; i < value.length; ++i) { result[i] = $cast(kind, value[i]); }
        return result;
    }

    /**
     * @brief Compares GLSL composite values recursively.
     * @param a First value.
     * @param b Second value.
     */
    function $eq(a, b) {
        var i;
        if (!Array.isArray(a)) { return a === b; }
        if (!Array.isArray(b) || a.length !== b.length) { return false; }
        for (i = 0; i < a.length; ++i) { if (!$eq(a[i], b[i])) { return false; } }
        return true;
    }

    /**
     * @brief Computes the exact low 32 bits of an integer product.
     * @param a First integer operand.
     * @param b Second integer operand.
     */
    function $imul(a, b) {
        var al = a & 65535, bl = b & 65535;
        return (al * bl + ((((a >>> 16) * bl + al * (b >>> 16)) & 65535) << 16)) | 0;
    }

    /**
     * @brief Applies a statically emitted operation to corresponding components.
     * @param op Scalar operation emitted from the AST.
     * @param a Left operand.
     * @param b Right operand or broadcast scalar.
     */
    function $map(op, a, b) {
        var i, result, left = Array.isArray(a), right = Array.isArray(b);
        if (!left && !right) { return op(a, b); }
        result = new Array(left ? a.length : b.length);
        for (i = 0; i < result.length; ++i) {
            result[i] = $map(op, left ? a[i] : a, right ? b[i] : b);
        }
        return result;
    }

    /**
     * @brief Copies selected vector components in their requested order.
     * @param value Source vector.
     * @param lanes Component ordinals.
     */
    function $swizzle(value, lanes) {
        var i, result = new Array(lanes.length);
        for (i = 0; i < lanes.length; ++i) { result[i] = value[lanes[i]]; }
        return result;
    }

    /**
     * @brief Writes a swizzle after copying its incoming components.
     * @param value Destination vector.
     * @param lanes Destination component ordinals.
     * @param replacement Incoming vector.
     */
    function $writeSwizzle(value, lanes, replacement) {
        var i, copy = $copy(replacement);
        for (i = 0; i < lanes.length; ++i) { value[lanes[i]] = copy[i]; }
        return copy;
    }

    /**
     * @brief Captures the array or structure element used for copy-out.
     * @param base Containing value.
     * @param index Evaluated element index.
     */
    function $elementRef(base, index) {
        return [function () { return base[index]; },
            function (value) { base[index] = $copy(value); }];
    }

    /**
     * @brief Captures vector components used for copy-out.
     * @param base Containing vector.
     * @param lanes Ordered component ordinals.
     */
    function $swizzleRef(base, lanes) {
        return [function () { return $swizzle(base, lanes); },
            function (value) { $writeSwizzle(base, lanes, value); }];
    }

    /**
     * @brief Reads a host binding or a shader-side default.
     * @param name Shader input name.
     * @param fallback Value used when the host omits the input.
     */
    function $input(name, fallback) {
        return $bindings && Object.prototype.hasOwnProperty.call($bindings, name) ?
            $copy($bindings[name]) : fallback;
    }

    /**
     * @brief Computes the dot product of two vectors.
     * @param a First vector.
     * @param b Second vector.
     */
    function $dot(a, b) {
        var i, sum = 0;
        for (i = 0; i < a.length; ++i) { sum += a[i] * b[i]; }
        return sum;
    }

    /**
     * @brief Multiplies a column-major matrix by a vector.
     * @param a Left matrix.
     * @param b Right vector.
     */
    function $mv(a, b) {
        var r, c, result = $zeroArray(a[0].length, 0);
        for (c = 0; c < a.length; ++c) {
            for (r = 0; r < result.length; ++r) { result[r] += a[c][r] * b[c]; }
        }
        return result;
    }

    /**
     * @brief Multiplies a vector by a column-major matrix.
     * @param a Left vector.
     * @param b Right matrix.
     */
    function $vm(a, b) { return b.map(function (col) { return $dot(a, col); }); }
    /**
     * @brief Multiplies two column-major matrices.
     * @param a Left matrix.
     * @param b Right matrix.
     */
    function $mm(a, b) { return b.map(function (col) { return $mv(a, col); }); }

    /**
     * @brief Interpolates or selects a scalar component.
     * @param a First component.
     * @param b Second component.
     * @param c Numeric interpolation weight or Boolean selection.
     */
    function $mix(a, b, c) { return typeof c === "boolean" ? (c ? b : a) : a * (1 - c) + b * c; }

    /**
     * @brief Clamps a scalar component to its specified range.
     * @param a Value to clamp.
     * @param b Lower bound.
     * @param c Upper bound.
     */
    function $clamp(a, b, c) { return Math.min(Math.max(a, b), c); }
    /**
     * @brief Returns a step function evaluated at the requested point.
     * @param edge Threshold.
     * @param value Input to compare with the threshold.
     */
    function $step(edge, value) { return value < edge ? 0 : 1; }
    /**
     * @brief Extracts the nonnegative fractional part.
     * @param a Input component.
     */
    function $fract(a) { return a - Math.floor(a); }
    /**
     * @brief Computes the GLSL floor-based remainder.
     * @param a Dividend.
     * @param b Divisor.
     */
    function $mod(a, b) { return a - b * Math.floor(a / b); }
    /**
     * @brief Computes the Euclidean vector length.
     * @param a Input vector.
     */
    function $length(a) { return Math.sqrt($dot(a, a)); }

    /**
     * @brief Scales a value to unit length.
     * @param kind Encoded result component type.
     * @param a Scalar or vector input.
     */
    function $normalize(kind, a) {
        var scale = Array.isArray(a) ? $length(a) : Math.abs(a);
        return $map(function (x) { return $scalar(kind, x / scale); }, a, 0);
    }

    /**
     * @brief Applies a builtin independently to each output lane.
     * @param kind Encoded result component type.
     * @param width Output vector width.
     * @param op Scalar builtin.
     * @param args Scalar or vector inputs.
     */
    function $lanes(kind, width, op, args) {
        var i, j, result = new Array(width), components = new Array(args.length);
        for (i = 0; i < width; ++i) {
            for (j = 0; j < args.length; ++j) {
                components[j] = Array.isArray(args[j]) ? args[j][i] : args[j];
            }
            result[i] = $scalar(kind, op.apply(null, components));
        }
        return result;
    }

    /**
     * @brief Interpolates a cubic transition between two edges.
     * @param a Lower edge.
     * @param b Upper edge.
     * @param x Input value.
     */
    function $smoothstep(a, b, x) {
        var t = Math.min(Math.max((x - a) / (b - a), 0), 1);
        return t * t * (3 - 2 * t);
    }

    /**
     * @brief Invokes a sampling function supplied by the host.
     * @param name Resolved builtin spelling.
     * @param args Positional GLSL arguments.
     */
    function $host(name, args) {
        if (!$hooks || !Object.prototype.hasOwnProperty.call($hooks, name) ||
            typeof $hooks[name] !== "function") {
            throw new TypeError("Missing shader built-in hook " + name);
        }
        return $hooks[name].apply(null, args);
    }

    /**
     * @brief Appends constructor components in GLSL column-major order.
     * @param value Scalar or composite argument.
     * @param destination Flat component array.
     */
    function $flatten(value, destination) {
        var i;
        if (Array.isArray(value)) {
            for (i = 0; i < value.length; ++i) { $flatten(value[i], destination); }
        } else {
            destination.push(value);
        }
    }

    /**
     * @brief Constructs a scalar, vector or matrix from typed arguments.
     * @param kind Encoded component type.
     * @param columns Matrix columns, or zero for non-matrix values.
     * @param rows Matrix rows or vector width.
     * @param args Source constructor arguments.
     */
    function $construct(kind, columns, rows, args) {
        var c, r, i, source, result, flat = [];
        if (columns === 0 && rows === 1) {
            return $scalar(kind, Array.isArray(args[0]) ? args[0][0] : args[0]);
        }
        if (columns === 0 && args.length === 1 && !Array.isArray(args[0])) {
            return $zeroArray(rows, $scalar(kind, args[0]));
        }
        if (columns > 0 && args.length === 1 &&
            (!Array.isArray(args[0]) || Array.isArray(args[0][0]))) {
            source = args[0];
            result = new Array(columns);
            for (c = 0; c < columns; ++c) {
                result[c] = new Array(rows);
                for (r = 0; r < rows; ++r) {
                    result[c][r] = $scalar(kind, !Array.isArray(source) ?
                        (c === r ? source : 0) :
                        (c < source.length && r < source[c].length ? source[c][r] : +(c === r)));
                }
            }
            return result;
        }
        $flatten(args, flat);
        if (columns === 0) {
            result = new Array(rows);
            for (i = 0; i < rows; ++i) { result[i] = $scalar(kind, flat[i]); }
        } else {
            result = new Array(columns);
            for (c = 0; c < columns; ++c) {
                result[c] = new Array(rows);
                for (r = 0; r < rows; ++r) { result[c][r] = $scalar(kind, flat[c * rows + r]); }
            }
        }
        return result;
    }
)JS";

}

#endif
