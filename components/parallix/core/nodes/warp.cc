/**
 * @file warp.cc
 * @brief Map documented built-ins to checked portable graph expansions when available.
 */

#include "warp.h"

#include "float64-access.h"

#include "array-access.h"
#include "fabric-access.h"
#include "atomic.h"
#include "decompose.h"
#include "diagnostic.h"
#include "hash-grid.h"
#include "float16-access.h"
#include "integer-access.h"
#include "linear-access.h"
#include "noise.h"
#include "random.h"
#include "scalar.h"
#include "query.h"
#include "texture.h"
#include "tile.h"
#include "tile-factor.h"
#include "tile-fft.h"
#include "tile-stack.h"
#include "tile-write.h"
#include "tuple-access.h"
#include "volume.h"
#include "warp-adapter.h"
#include "warp-tile.h"
#include "../dispatch.h"
#include "../ir/recording.h"

#include <algorithm>
#include <iterator>
#include <optional>
#include <stdexcept>
#include <string>

namespace XOS::Parallix::Warp {

namespace {
/**
 * @brief Bind two complex planes without treating shared handles as scalar coordinates.
 * @tparam Operation Forward or inverse unnormalized transform.
 * @param real Real plane in register or shared storage.
 * @param imag Matching imaginary plane.
 * @return The transformed pair in the same representation.
 * @throws std::logic_error For incompatible shapes, element types or recording scopes.
 */
template <auto Operation>
Vector2 TransformPlanes(Value real, Value imag) {
    return Operation({real, imag});
}

/**
 * @brief Pack the flattened f32 vector of a named lattice-field invocation.
 * @param coords Two to four ordered coordinate snapshots.
 * @return Scoped position, validated as a vector by the noise operation.
 * @throws std::logic_error For malformed components or scope.
 */
Value Position(std::span<const Value> coords) {
    return XOS::Parallix::Detail::PackLinear(coords.size(), 0, {coords.begin(), coords.end()});
}

/**
 * @brief Read a statically typed argument retained for a named call.
 * @tparam T Shape, element encoding or callable signature.
 * @param handle Argument from Dimensions, DType, Expression or Function.
 * @return Checked copy valid in the current recording.
 * @throws std::logic_error For invalid kind, recording or scope.
 */
template <typename T>
T Argument(Value handle) {
    return XOS::Parallix::Detail::Recording::Current().Recall<T>(handle);
}

/**
 * @brief Resolve a fixed shape given as a dimension tuple or one integer literal.
 * @param value Typed shape handle or unsigned constant.
 * @return The extents in logical order.
 * @throws std::logic_error For a dynamic dimension or unsupported shape.
 */
ArrayShape ShapeArgument(Value value) {
    auto& recording = XOS::Parallix::Detail::Recording::Current();
    if (recording.IsObject(value)) {
        return Argument<ArrayShape>(value);
    }
    const auto& node = recording.Resolve(value);
    if (node.op_ != Op::UINT || node.data_ > INT32_MAX) {
        throw std::invalid_argument("Array dimensions must be static integers");
    }
    return {static_cast<int>(node.data_)};
}

/**
 * @brief Evaluate a host-only scalar expression during graph construction.
 * @param expression Captured callable or previously recorded literal.
 * @return One scalar literal with no device callback.
 * @throws std::logic_error For dynamic nodes, nonfinite constants or invalid handles.
 */
Value Evaluate(Value expression) {
    auto& recording = XOS::Parallix::Detail::Recording::Current();
    if (!recording.IsObject(expression)) {
        const auto op = recording.Resolve(expression).op_;
        if (op != Op::UINT && op != Op::LITERAL) {
            throw std::invalid_argument("Static expressions cannot depend on runtime values");
        }
        return expression;
    }
    const auto result = Argument<ConstantExpression>(expression)();
    if (const auto* word = std::get_if<std::uint32_t>(&result)) {
        return UInt(*word);
    }
    return Constant(std::get<float>(result));
}

/**
 * @brief Read the leading dimension of an array, tuple or shaped shared tile.
 * @param value Array, tuple, binding or tile handle.
 * @return Unsigned extent of axis zero.
 * @throws std::logic_error For a scalar tile or invalid operand.
 */
Value LeadingSize(Value value) {
    if (const auto members = XOS::Parallix::Detail::ReadTuple(value)) {
        return UInt(static_cast<std::uint32_t>(members->size()));
    }
    const auto& recording = XOS::Parallix::Detail::Recording::Current();
    if (recording.IsObject(value) && !XOS::Parallix::Detail::IsArray(value) &&
        !XOS::Parallix::Detail::IsFabric(value)) {
        const auto shape = TileShapeOf(value);
        if (shape.empty()) {
            throw std::invalid_argument("A scalar tile has no leading dimension");
        }
        return UInt(shape.front());
    }
    return Extent(value, 0);
}

/**
 * @brief Validate a scalar identity operation without inserting a redundant instruction.
 * @param x Input graph value.
 * @return Original float handle.
 * @throws std::logic_error For non-floating inputs or expired graph handles.
 */
Value ScalarIdentity(Value x) {
    if (XOS::Parallix::Detail::IsFloat64(x)) {
        (void)Bits64(x);
        return x;
    }
    if (XOS::Parallix::Detail::IsFloat16(x)) {
        (void)Bits16(x);
        return x;
    }
    if (XOS::Parallix::Detail::Recording::Current().Resolve(x).type_ != "f32") {
        throw std::logic_error("Expected a scalar float");
    }
    return x;
}

/**
 * @brief Build a fixed-size f32 identity from a recorded dimension.
 * @param args Exactly one positive unsigned literal.
 * @return Matrix components in row-major order.
 * @throws std::logic_error For dynamic, invalid or unsupported dimensions.
 */
std::vector<Value> IdentityComponents(std::span<const Value> args) {
    const auto matrix = XOS::Parallix::Detail::TryLinear("identity", args);
    if (!matrix) {
        throw std::invalid_argument("Expected one identity dimension");
    }
    return XOS::Parallix::Detail::ReadLinear(*matrix)->elements_;
}

/**
 * @brief Keep all atomic arities on the same checked path as the C++ factories.
 * @param name Unqualified kernel name.
 * @return Descriptor accepting one through four coordinates.
 */
template <AtomicOp Operation>
constexpr Builtin BindAtomic(std::string_view name) {
    constexpr std::size_t kMinimum = Operation == AtomicOp::CAS ? 4 : 3;
    return {
        name,
        "Utility",
        kMinimum,
        [](std::span<const Value> args) {
            const auto indices = args.subspan(1, args.size() - kMinimum + 1);
            if constexpr (Operation == AtomicOp::CAS) {
                return AtomicUpdate(
                    Operation, args.front(), indices, args.back(), args[args.size() - 2]);
            }
            return AtomicUpdate(Operation, args.front(), indices, args.back());
        },
        0,
        nullptr,
        {},
        kMinimum + 3};
}

/**
 * @brief Select cursor constructors from overloads that also accept callback visitors.
 */
using BoxCursor    = BvhQuery (*)(Value, const Vector3&, const Vector3&, std::optional<Value>);
using SphereCursor = BvhQuery (*)(Value, const Vector3&, Value, std::optional<Value>);
using PointQuery   = MeshPoint (*)(Value, const Vector3&, Value);
using ClosestRay   = RayHit (*)(Value, const Vector3&, const Vector3&, Value, std::optional<Value>);
using MeshSphereCursor = BvhQuery (*)(Value, const Vector3&, Value);

/**
 * @brief Keep the public name inventory independent of graph construction. The benchmark
 * cross-checks each group and name against the versioned API snapshot.
 */
constexpr Builtin kBuiltins[] = {

    /*
     * Utility.
     */
    {"array", "Utility", 3, [](std::span<const Value> a) {
        return Array(a[0], ShapeArgument(a[1]), Argument<ScalarType>(a[2]));
    }},
    BindAtomic<AtomicOp::ADD>("atomic_add"),
    BindAtomic<AtomicOp::AND>("atomic_and"),
    BindAtomic<AtomicOp::CAS>("atomic_cas"),
    BindAtomic<AtomicOp::EXCHANGE>("atomic_exch"),
    BindAtomic<AtomicOp::MAX>("atomic_max"),
    BindAtomic<AtomicOp::MIN>("atomic_min"),
    BindAtomic<AtomicOp::OR>("atomic_or"),
    BindAtomic<AtomicOp::SUB>("atomic_sub"),
    BindAtomic<AtomicOp::XOR>("atomic_xor"),
    Detail::Bind<BlockDim>("block_dim", "Utility"),
    {"breakpoint", "Utility", 0, nullptr, 0, [](std::span<const Value>) {
        Breakpoint();
        return std::vector<Value>{};
    }},
    {"cast", "Utility", 2, [](std::span<const Value> a) {
        return Cast(a[0], Argument<ScalarType>(a[1]));
    }},
    {"empty", "Utility", 2, [](std::span<const Value> a) {
        return Empty(ShapeArgument(a[0]), Argument<ScalarType>(a[1]));
    }},
    {"expect_near", "Utility", 2, nullptr, 0, [](std::span<const Value> a) {
        if (a.size() == 2 || a.size() == 3) {
            ExpectNear(a[0], a[1], a.size() == 3 ? std::optional{a[2]} : std::nullopt);
        } else if (a.size() == 6 || a.size() == 7) {
            ExpectNear(Vector3{a[0], a[1], a[2]}, Vector3{a[3], a[4], a[5]},
                       a.size() == 7 ? std::optional{a[6]} : std::nullopt);
        } else {
            throw std::invalid_argument("Expected two scalars or two vec3 operands");
        }
        return std::vector<Value>{};
    }, {}, 7},
    Detail::Bind<LeadingSize>("len", "Utility"),
    /*
     * Weight each endpoint separately. Subtracting opposite finite maxima
     * before scaling overflows and also changes rounding for ordinary inputs.
     */
    {"lerp", "Utility", 3, [](std::span<const Value> a) {
        if (XOS::Parallix::Detail::IsFloat64(a[0])) {
            return XOS::Parallix::Detail::Lerp64(a[0], a[1], a[2]);
        }
        const auto left=a[0],right=a[1],t=a[2];
        const auto scale=XOS::Parallix::Detail::FloatLike(t,1.0f) - t;
        auto& graph=XOS::Parallix::Detail::Recording::Current();
        if (graph.IsObject(left) || graph.IsObject(right) || graph.IsObject(t)) {
            return left*scale+right*t;
        }
        /*
         * Warp's compiled scalar kernel adds the weighted right endpoint
         * first. Its weight derivative subtracts two products explicitly,
         * retaining NaN signs that a separate unary negation would flip.
         */
        const auto result=right*t+left*scale;
        return graph.WithPullbacks(std::array{left,right,t},result,[=](Value seed){
            return std::vector<Value>{seed*scale,seed*t,right*seed-left*seed};
        });
    }},
    {"print", "Utility", 1, nullptr, 3, [](std::span<const Value> a) {
        if (a.size() == 1) {
            Print(a[0]);
        } else {
            Print(Vector3{a[0], a[1], a[2]});
        }
        return std::vector<Value>{};
    }},
    {"printf", "Utility", 1, nullptr, 0, [](std::span<const Value> a) {
        Printf(Argument<std::string>(a.front()), a.subspan(1));
        return std::vector<Value>{};
    }, {}, 33},
    {"select", "Utility", 3, nullptr, 0, nullptr,
     "wp.select() has been removed. Use wp.where(cond, value_if_true, value_if_false) instead."},
    Detail::Bind<SmoothStep>("smoothstep", "Utility"),
    {"tid", "Utility", 0, [](std::span<const Value>) { return Tid(); }},
    {"where", "Utility", 3, [](std::span<const Value> a) {
        namespace Graph = XOS::Parallix::Detail;
        const auto condition = Graph::IsInteger(a[0]) ? Graph::IntegerTruth(a[0]) : a[0];
        return Select(condition, a[1], a[2]);
    }},
    {"zeros", "Utility", 2, [](std::span<const Value> a) {
        return Zeros(ShapeArgument(a[0]), Argument<ScalarType>(a[1]));
    }},

    /*
     * Geometry.
     */
    Detail::Bind<BvhGetGroupRoot>("bvh_get_group_root", "Geometry"),
    Detail::Bind<static_cast<BoxCursor>(BvhQueryAabb)>("bvh_query_aabb", "Geometry"),
    Detail::Bind<TileBvhQueryAabb>("bvh_query_aabb_tiled", "Geometry"),
    Detail::Bind<BvhQueryCapsule>("bvh_query_capsule", "Geometry"),
    Detail::Bind<BvhQueryNext>("bvh_query_next", "Geometry"),
    Detail::Bind<TileBvhQueryNext>("bvh_query_next_tiled", "Geometry"),
    Detail::Bind<static_cast<BoxCursor>(BvhQueryRay)>("bvh_query_ray", "Geometry"),
    Detail::Bind<TileBvhQueryRay>("bvh_query_ray_tiled", "Geometry"),
    Detail::Bind<static_cast<SphereCursor>(BvhQuerySphere)>("bvh_query_sphere", "Geometry"),
    Detail::Bind<ClosestPointEdgeEdge>("closest_point_edge_edge", "Geometry"),
    Detail::Bind<HashGridPointId>("hash_grid_point_id", "Geometry"),
    Detail::Bind<+[](Value table, const Vector3& center, Value radius, std::optional<Value> group) {
        return group ? HashGridQuery(table, center, radius, *group)
                     : HashGridQuery(table, center, radius);
     }
    >("hash_grid_query", "Geometry"),
    Detail::Bind<HashGridQueryNext>("hash_grid_query_next", "Geometry"),
    Detail::Bind<IntersectTriTri>("intersect_tri_tri", "Geometry"),
    Detail::Bind<MeshEvalFaceNormal>("mesh_eval_face_normal", "Geometry"),
    Detail::Bind<MeshEvalPosition>("mesh_eval_position", "Geometry"),
    Detail::Bind<MeshEvalVelocity>("mesh_eval_velocity", "Geometry"),
    Detail::Bind<MeshGet>("mesh_get", "Geometry"),
    Detail::Bind<MeshGetBvh>("mesh_get_bvh", "Geometry"),
    Detail::Bind<MeshGetGroupRoot>("mesh_get_group_root", "Geometry"),
    Detail::Bind<MeshGetIndex>("mesh_get_index", "Geometry"),
    Detail::Bind<MeshGetPoint>("mesh_get_point", "Geometry"),
    Detail::Bind<MeshGetVelocity>("mesh_get_velocity", "Geometry"),
    Detail::Bind<MeshQueryAabb>("mesh_query_aabb", "Geometry"),
    Detail::Bind<MeshQueryAabbNext>("mesh_query_aabb_next", "Geometry"),
    Detail::Bind<TileMeshQueryAabbNext>("mesh_query_aabb_next_tiled", "Geometry"),
    Detail::Bind<TileMeshQueryAabb>("mesh_query_aabb_tiled", "Geometry"),
    Detail::Bind<static_cast<PointQuery>(MeshQueryFurthestPointNoSign)>("mesh_query_furthest_point_no_sign", "Geometry"),
    Detail::Bind<MeshQueryNext>("mesh_query_next", "Geometry"),
    Detail::Bind<static_cast<PointQuery>(MeshQueryPoint)>("mesh_query_point", "Geometry"),
    Detail::Bind<static_cast<PointQuery>(MeshQueryPointNoSign)>("mesh_query_point_no_sign", "Geometry"),
    Detail::Bind<+[](Value mesh, const Vector3& point, Value bound, std::optional<Value> epsilon) {
        return MeshQueryPointSignNormal(mesh, point, bound, epsilon);
     }
    >("mesh_query_point_sign_normal", "Geometry"),
    Detail::Bind<+[](Value mesh, const Vector3& point, Value bound) {
        return MeshQueryPointSignParity(mesh, point, bound);
     }
    >("mesh_query_point_sign_parity", "Geometry"),
    Detail::Bind<+[](Value mesh, const Vector3& point, Value bound) {
        return MeshQueryPointSignWindingNumber(mesh, point, bound);
     }
    >("mesh_query_point_sign_winding_number", "Geometry"),
    Detail::Bind<static_cast<ClosestRay>(MeshQueryRay)>("mesh_query_ray", "Geometry"),
    Detail::Bind<MeshQueryRayAnyHit>("mesh_query_ray_anyhit", "Geometry"),
    Detail::Bind<MeshQueryRayCountIntersections>("mesh_query_ray_count_intersections", "Geometry"),
    Detail::Bind<static_cast<MeshSphereCursor>(MeshQuerySphere)>("mesh_query_sphere", "Geometry"),

    /*
     * Textures.
     */
    {"texture_sample", "Textures", 2, nullptr, 0, XOS::Parallix::Detail::SampleTextureArguments, {}, 5},

    /*
     * Volumes.
     */
    Detail::Bind<VolumeIndexToWorld>("volume_index_to_world", "Volumes"),
    Detail::Bind<VolumeIndexToWorldDir>("volume_index_to_world_dir", "Volumes"),
    Detail::Bind<VolumeLookupF>("volume_lookup", "Volumes"),
    Detail::Bind<VolumeLookupF>("volume_lookup_f", "Volumes"),
    Detail::Bind<VolumeLookupI>("volume_lookup_i", "Volumes"),
    Detail::Bind<VolumeLookupIndex>("volume_lookup_index", "Volumes"),
    Detail::Bind<VolumeLookupV>("volume_lookup_v", "Volumes"),
    Detail::Bind<VolumeSampleF>("volume_sample", "Volumes"),
    Detail::Bind<VolumeSampleF>("volume_sample_f", "Volumes"),
    Detail::Bind<VolumeSampleGradF>("volume_sample_grad", "Volumes"),
    Detail::Bind<VolumeSampleGradF>("volume_sample_grad_f", "Volumes"),
    Detail::Bind<VolumeSampleGradIndex>("volume_sample_grad_index", "Volumes"),
    Detail::Bind<VolumeSampleI>("volume_sample_i", "Volumes"),
    Detail::Bind<VolumeSampleIndex>("volume_sample_index", "Volumes"),
    Detail::Bind<VolumeSampleV>("volume_sample_v", "Volumes"),
    Detail::Bind<VolumeStoreF>("volume_store", "Volumes"),
    Detail::Bind<VolumeStoreF>("volume_store_f", "Volumes"),
    Detail::Bind<VolumeStoreI>("volume_store_i", "Volumes"),
    Detail::Bind<VolumeStoreV>("volume_store_v", "Volumes"),
    Detail::Bind<VolumeVoxelCount>("volume_voxel_count", "Volumes"),
    Detail::Bind<VolumeWorldToIndex>("volume_world_to_index", "Volumes"),
    Detail::Bind<VolumeWorldToIndexDir>("volume_world_to_index_dir", "Volumes"),

    /*
     * Code Generation.
     */
    Detail::Bind<Evaluate>("static", "Code Generation"),

    /*
     * Other.
     */
    {"lower_bound",
     "Other", 2,
     [](std::span<const Value> a) {
         return a.size() == 2 ? LowerBound(a[0], a[1]) : LowerBound(a[0], a[1], a[2], a[3]);
     }, 4},

    /*
     * Random.
     */
    {"curlnoise", "Random", 6, [](std::span<const Value> a) {
        const auto n = a.size() - 4;
        return CurlNoise(a[0], Position(a.subspan(1, n)), a[n + 1], a[n + 2], a[n + 3]);
    }, 0, nullptr, {}, 8},
    {"noise", "Random", 2, [](std::span<const Value> a) {
        return Noise(a[0], a.size() == 2 ? a[1] : Position(a.subspan(1)));
    }, 0, nullptr, {}, 5},
    {"pnoise", "Random", 3, [](std::span<const Value> a) {
        const auto n = (a.size() - 1) / 2;
        return PNoise(a[0], n == 1 ? a[1] : Position(a.subspan(1, n)), a.last(n));
    }, 0, nullptr, {}, 9, 2},
    Detail::Bind<Poisson>("poisson", "Random"),
    {"rand_init",
     "Random", 2,
     [](std::span<const Value> a) { return a.size() == 1 ? RandInit(a[0]) : RandInit(a[0], a[1]); },
     1},
    {"randf",
     "Random", 1,
     [](std::span<const Value> a) { return a.size() == 1 ? RandF(a[0]) : RandF(a[0], a[1], a[2]); },
     3},
    {"randi", "Random", 1, [](std::span<const Value> a) {
 return a.size() == 1 ? RandI(a[0]) : RandI(a[0], a[1], a[2]);
}, 3},
    Detail::Bind<RandN>("randn", "Random"),
    {"randu",
     "Random", 1,
     [](std::span<const Value> a) { return a.size() == 1 ? RandU(a[0]) : RandU(a[0], a[1], a[2]); },
     3},
    Detail::Bind<SampleCdf>("sample_cdf", "Random"),
    {"sample_triangle",
     "Random", 1,
     nullptr, 0,
     [](std::span<const Value> args) {
         const auto point = SampleTriangle(args[0]);
         return std::vector<Value>{point.x_, point.y_};
     }},
    Detail::Bind<SampleUnitCube>("sample_unit_cube", "Random"),
    {"sample_unit_disk",
     "Random", 1,
     nullptr, 0,
     [](std::span<const Value> args) {
         const auto point = SampleUnitDisk(args[0]);
         return std::vector<Value>{point.x_, point.y_};
     }},
    Detail::Bind<SampleUnitHemisphere>("sample_unit_hemisphere", "Random"),
    Detail::Bind<SampleUnitHemisphereSurface>("sample_unit_hemisphere_surface", "Random"),
    {"sample_unit_ring",
     "Random", 1,
     nullptr, 0,
     [](std::span<const Value> args) {
         const auto point = SampleUnitRing(args[0]);
         return std::vector<Value>{point.x_, point.y_};
     }},
    Detail::Bind<SampleUnitSphere>("sample_unit_sphere", "Random"),
    Detail::Bind<SampleUnitSphereSurface>("sample_unit_sphere_surface", "Random"),
    {"sample_unit_square",
     "Random", 1,
     nullptr, 0,
     [](std::span<const Value> args) {
         const auto point = SampleUnitSquare(args[0]);
         return std::vector<Value>{point.x_, point.y_};
     }},

    /*
     * Tile Primitives.
     */
    Detail::Bind<Tile>("tile", "Tile Primitives"),
    Detail::Bind<TileArange>("tile_arange", "Tile Primitives"),
    Detail::Bind<TileArgMax>("tile_argmax", "Tile Primitives"),
    Detail::Bind<TileArgMin>("tile_argmin", "Tile Primitives"),
    {"tile_assign", "Tile Primitives", 2, nullptr, 3, [](std::span<const Value> a) {
        TileAssign(a[0], a[1], a.size() == 3 ? Argument<TileShape>(a[2]) : TileShape{});
        return std::vector<Value>{};
    }},
    {"tile_astype", "Tile Primitives", 2, [](std::span<const Value> a) {
        return TileAsType(a[0], Argument<TileType>(a[1]));
    }},
    {"tile_atomic_add", "Tile Primitives", 2, [](std::span<const Value> a) {
        bool check = true;
        if (a.size() == 4) {
            const auto& flag = XOS::Parallix::Detail::Recording::Current().Resolve(a[3]);
            if (flag.op_ != Op::UINT || flag.data_ > 1) {
                throw std::invalid_argument("Expected a constant bounds_check flag");
            }
            check = flag.data_ != 0;
        }
        return TileAtomicAdd(a[0],a[1],a.size()>2 ? std::optional{a[2]} : std::nullopt,check);
    }, 0, nullptr, {}, 4},
    {"tile_atomic_add_indexed", "Tile Primitives", 3, [](std::span<const Value> a) {
        unsigned axis = 0;
        if (a.size() == 5) {
            const auto& arg = XOS::Parallix::Detail::Recording::Current().Resolve(a[4]);
            if (arg.op_ != Op::UINT || arg.data_ >= 4) {
                throw std::invalid_argument("Expected a constant tile atomic axis from 0 to 3");
            }
            axis = static_cast<unsigned>(arg.data_);
        }
        return TileAtomicAddIndexed(a[0],a[1],a[2],a.size()>3 ? std::optional{a[3]} : std::nullopt,axis);
    }, 0, nullptr, {}, 5},
    Detail::Bind<TileAxpy>("tile_axpy", "Tile Primitives"),
    Detail::Bind<TileBroadcast>("tile_broadcast", "Tile Primitives"),
    Detail::Bind<TileBvhQueryAabb>("tile_bvh_query_aabb", "Tile Primitives"),
    Detail::Bind<TileBvhQueryNext>("tile_bvh_query_next", "Tile Primitives"),
    Detail::Bind<TileBvhQueryRay>("tile_bvh_query_ray", "Tile Primitives"),
    Detail::Bind<TileCholesky>("tile_cholesky", "Tile Primitives"),
    {"tile_cholesky_inplace", "Tile Primitives", 1, nullptr, 0,
     [](std::span<const Value> a) {
         bool clear = true;
         if (a.size() == 3) {
             const auto& flag = XOS::Parallix::Detail::Recording::Current().Resolve(a[2]);
             if (flag.op_ != Op::UINT || flag.data_ > 1) {
                 throw std::invalid_argument("Expected UInt(0) or UInt(1) for zero_opposite");
             }
             clear = flag.data_ != 0;
         }
         TileCholeskyInplace(a[0], a.size() > 1 ? std::optional{a[1]} : std::nullopt, clear);
         return std::vector<Value>{};
     }, {}, 3},
    Detail::Bind<TileCholeskySolve>("tile_cholesky_solve", "Tile Primitives"),
    Detail::Bind<TileCholeskySolveInplace>("tile_cholesky_solve_inplace", "Tile Primitives"),
    Detail::Bind<TileDiagAdd>("tile_diag_add", "Tile Primitives"),
    Detail::Bind<TileDot>("tile_dot", "Tile Primitives"),
    {"tile_empty", "Tile Primitives", 1, [](std::span<const Value> a) {
        const auto type = a.size() == 2 ? Argument<TileType>(a[1]) : TileType::F32;
        return TileEmpty(ShapeArgument(a[0]), type);
    }, 2},
    {"tile_extract", "Tile Primitives", 2, [](std::span<const Value> a) {
        return a.size()==2 ? TileExtract(a[0],a[1]) : TileExtract(a[0],a.subspan(1));
    }, 0, nullptr, {}, 7},
    Detail::Bind<TransformPlanes<TileFft>>("tile_fft", "Tile Primitives"),
    {"tile_from_thread", "Tile Primitives", 2, [](std::span<const Value> a) {
        if(a.size()==2) {
            return TileFromThread(a[0],a[1]);
        }
        return TileFromThread(ShapeArgument(a[0]),a[1],a[2]);
    }, 3},
    Detail::Bind<TileFull>("tile_full", "Tile Primitives"),
    Detail::Bind<TransformPlanes<TileIfft>>("tile_ifft", "Tile Primitives"),
    Detail::Bind<TileLdlt>("tile_ldlt", "Tile Primitives"),
    Detail::Bind<TileLoad>("tile_load", "Tile Primitives"),
    Detail::Bind<TileLoadIndexed>("tile_load_indexed", "Tile Primitives"),
    Detail::Bind<TileLowerSolve>("tile_lower_solve", "Tile Primitives"),
    Detail::Bind<TileLowerSolveInplace>("tile_lower_solve_inplace", "Tile Primitives"),
    Detail::Bind<TileLu>("tile_lu", "Tile Primitives"),
    {"tile_map", "Tile Primitives", 2, [](std::span<const Value> a) {
        if (a.size() == 2) {
            return TileMap(a[1], Argument<std::function<Value(Value)>>(a[0]));
        }
        if (a.size() == 3) {
            return TileMap(a[1], a[2], Argument<std::function<Value(Value, Value)>>(a[0]));
        }
        return TileMap(a.subspan(1), Argument<std::function<Value(std::span<const Value>)>>(a[0]));
    }, 3, nullptr, {}, 9},
    {"tile_matmul", "Tile Primitives", 2, [](std::span<const Value> a) {
        return a.size() == 2 ? TileMatMul(a[0], a[1]) : TileMatMul(a[0], a[1], a[2]);
    }, 3},
    Detail::Bind<TileMax>("tile_max", "Tile Primitives"),
    Detail::Bind<TileMeshQueryAabb>("tile_mesh_query_aabb", "Tile Primitives"),
    Detail::Bind<TileMeshQueryAabbNext>("tile_mesh_query_aabb_next", "Tile Primitives"),
    Detail::Bind<TileMin>("tile_min", "Tile Primitives"),
    Detail::Bind<TileOnes>("tile_ones", "Tile Primitives"),
    Detail::Bind<TileQueryValid>("tile_query_valid", "Tile Primitives"),
    {"tile_randf", "Tile Primitives", 1, [](std::span<const Value> a) {
        if (a.size() == 2 || a.size() == 4) {
            const auto shape = ShapeArgument(a[0]);
            return a.size() == 2 ? TileRandF(shape, a[1]) : TileRandF(shape, a[1], a[2], a[3]);
        }
        return a.size() == 1 ? TileRandF(a[0]) : TileRandF(a[0], a[1], a[2]);
    }, 0, nullptr, {}, 4},
    {"tile_randi", "Tile Primitives", 1, [](std::span<const Value> a) {
        if (a.size() == 2 || a.size() == 4) {
            const auto shape = ShapeArgument(a[0]);
            return a.size() == 2 ? TileRandI(shape, a[1]) : TileRandI(shape, a[1], a[2], a[3]);
        }
        return a.size() == 1 ? TileRandI(a[0]) : TileRandI(a[0], a[1], a[2]);
    }, 0, nullptr, {}, 4},
    {"tile_reduce", "Tile Primitives", 2, [](std::span<const Value> a) {
        const auto combine = Argument<std::function<Value(Value, Value)>>(a[0]);
        if (a.size() == 2) {
            /*
             * Warp exposes a one-element tile. The C++ reduction broadcasts
             * the scalar, so keep one logical element for named consumers.
             */
            return TileView(TileReduce(a[1], combine), {0}, {1});
        }
        const auto& axis = XOS::Parallix::Detail::Recording::Current().Resolve(a[2]);
        if (axis.op_ != Op::UINT || axis.data_ >= 4) {
            throw std::invalid_argument("Tile reduction axis must be a constant from 0 to 3");
        }
        return TileReduce(a[1], static_cast<int>(axis.data_), combine);
    }, 3},
    {"tile_reshape", "Tile Primitives", 2, [](std::span<const Value> a) {
        return TileReshape(a[0], Argument<TileShape>(a[1]));
    }},
    Detail::Bind<TileScanExclusive>("tile_scan_exclusive", "Tile Primitives"),
    Detail::Bind<TileScanInclusive>("tile_scan_inclusive", "Tile Primitives"),
    Detail::Bind<TileScanMaxInclusive>("tile_scan_max_inclusive", "Tile Primitives"),
    Detail::Bind<TileScanMinInclusive>("tile_scan_min_inclusive", "Tile Primitives"),
    {"tile_scatter_add", "Tile Primitives", 4, [](std::span<const Value> a) {
        if(a.size()==4) {
            return TileScatterAdd(a[0],a[1],a[2],a[3]);
        }
        return TileScatterAdd(a[0],a.subspan(1,a.size()-3),a[a.size()-2],a.back());
    }, 0, nullptr, {}, 7},
    {"tile_scatter_masked", "Tile Primitives", 4, [](std::span<const Value> a) {
        if(a.size()==4) {
            return TileScatterMasked(a[0],a[1],a[2],a[3]);
        }
        return TileScatterMasked(a[0],a.subspan(1,a.size()-3),a[a.size()-2],a.back());
    }, 0, nullptr, {}, 7},
    Detail::Bind<TileSliceIndexed>("tile_slice_indexed", "Tile Primitives"),
    {"tile_sort",
     "Tile Primitives", 2,
     nullptr, 0,
     [](std::span<const Value> args) {
         const auto result = TileSort(args[0], args[1]);
         return std::vector<Value>(result.begin(), result.end());
     }},
    {"tile_squeeze", "Tile Primitives", 1, [](std::span<const Value> a) {
        return TileSqueeze(a[0], a.size() == 2 ? Argument<TileShape>(a[1]) : TileShape{});
    }, 2},
    {"tile_stack", "Tile Primitives", 1, [](std::span<const Value> args) {
        const auto& capacity = XOS::Parallix::Detail::Recording::Current().Resolve(args[0]);
        if (capacity.op_ != Op::UINT) {
            throw std::invalid_argument("Tile stack capacity must be a u32 literal");
        }
        const auto type = args.size() == 2 ? Argument<ScalarType>(args[1]) : ScalarType::F32;
        return TileStack(static_cast<std::uint32_t>(capacity.data_), type);
    }, 2},
    Detail::Bind<TileStackClear>("tile_stack_clear", "Tile Primitives"),
    Detail::Bind<TileStackCount>("tile_stack_count", "Tile Primitives"),
    Detail::Bind<TileStackPop>("tile_stack_pop", "Tile Primitives"),
    Detail::Bind<TileStackPush>("tile_stack_push", "Tile Primitives"),
    Detail::Bind<TileStore>("tile_store", "Tile Primitives"),
    Detail::Bind<static_cast<void(*)(Value,Value,Value,std::optional<Value>)>(TileStoreIndexed)>("tile_store_indexed", "Tile Primitives"),
    {"tile_sum", "Tile Primitives", 1, [](std::span<const Value> a) {
        if (a.size()==1) {
            return TileSum(a[0]);
        }
        const auto& axis=XOS::Parallix::Detail::Recording::Current().Resolve(a[1]);
        if (axis.op_!=Op::UINT || axis.data_>=4) {
            throw std::invalid_argument("Expected a constant tile sum axis");
        }
        return TileSum(a[0],static_cast<int>(axis.data_));
    }, 2},
    Detail::Bind<TileTranspose>("tile_transpose", "Tile Primitives"),
    Detail::Bind<TileUpperSolve>("tile_upper_solve", "Tile Primitives"),
    Detail::Bind<TileUpperSolveInplace>("tile_upper_solve_inplace", "Tile Primitives"),
    {"tile_view", "Tile Primitives", 2, [](std::span<const Value> a) {
        const auto shape = a.size() == 3 ? Argument<TileShape>(a[2]) : TileShape{};
        return TileView(a[0], Argument<TileShape>(a[1]), shape);
    }, 3},
    Detail::Bind<TileZeros>("tile_zeros", "Tile Primitives"),
    Detail::Bind<Untile>("untile", "Tile Primitives"),

    /*
     * Operators.
     */
    {"add", "Operators", 2, [](std::span<const Value> a) { return a[0] + a[1]; }},
    {"bit_and", "Operators", 2, [](std::span<const Value> a) { return a[0] & a[1]; }},
    {"bit_or", "Operators", 2, [](std::span<const Value> a) { return a[0] | a[1]; }},
    {"bit_xor", "Operators", 2, [](std::span<const Value> a) { return a[0] ^ a[1]; }},
    {"div", "Operators", 2, [](std::span<const Value> a) { return a[0] / a[1]; }},
    {"div_approx",
     "Operators", 2,
     [](std::span<const Value> a) { return ScalarIdentity(a[0]) / ScalarIdentity(a[1]); }},
    {"floordiv", "Operators", 2, [](std::span<const Value> a) { return XOS::Parallix::Detail::IsInteger(a[0]) ? FloorDiv(a[0], a[1]) : Floor(a[0] / a[1]); }},
    {"invert", "Operators", 1, [](std::span<const Value> a) { return ~a[0]; }},
    {"lshift", "Operators", 2, [](std::span<const Value> a) { return a[0] << a[1]; }},
    {"mod", "Operators", 2, [](std::span<const Value> a) { return a[0] % a[1]; }},
    {"mul", "Operators", 2, [](std::span<const Value> a) { return a[0] * a[1]; }},
    {"neg", "Operators", 1, [](std::span<const Value> a) { return -a[0]; }},
    {"pos", "Operators", 1, [](std::span<const Value> a) {
        if (XOS::Parallix::Detail::IsInteger(a[0])) {
            (void)LowWord(a[0]);
            return a[0];
        }
        return ScalarIdentity(a[0]);
    }},
    {"rshift", "Operators", 2, [](std::span<const Value> a) { return a[0] >> a[1]; }},
    {"sub", "Operators", 2, [](std::span<const Value> a) { return a[0] - a[1]; }},
    Detail::Bind<XOS::Parallix::operator!>("unot", "Operators"),

    /*
     * Quaternion Math.
     */
    Detail::Bind<QuatFromAxisAngle>("quat_from_axis_angle", "Quaternion Math"),
    Detail::Bind<QuatFromEuler>("quat_from_euler", "Quaternion Math"),
    Detail::Bind<QuatFromMatrix>("quat_from_matrix", "Quaternion Math"),
    Detail::Bind<QuatIdentity>("quat_identity", "Quaternion Math"),
    Detail::Bind<QuatInverse>("quat_inverse", "Quaternion Math"),
    Detail::Bind<QuatRotate>("quat_rotate", "Quaternion Math"),
    Detail::Bind<QuatRotateInv>("quat_rotate_inv", "Quaternion Math"),
    Detail::Bind<QuatRpy>("quat_rpy", "Quaternion Math"),
    Detail::Bind<QuatSlerp>("quat_slerp", "Quaternion Math"),
    Detail::Bind<static_cast<AxisAngle (*)(const Quaternion&)>(QuatToAxisAngle)>("quat_to_axis_angle", "Quaternion Math"),
    Detail::Bind<QuatToEuler>("quat_to_euler", "Quaternion Math"),
    Detail::Bind<QuatToMatrix>("quat_to_matrix", "Quaternion Math"),
    Detail::Bind<QuatToRpy>("quat_to_rpy", "Quaternion Math"),
    Detail::Bind<QuatTwist>("quat_twist", "Quaternion Math"),
    Detail::Bind<QuatTwistAngle>("quat_twist_angle", "Quaternion Math"),
    Detail::Bind<QuatTwistAngleSigned>("quat_twist_angle_signed", "Quaternion Math"),
    Detail::Bind<+[](const Quaternion& q) { return q; }
    >("quaternion", "Quaternion Math"),

    /*
     * Scalar Math.
     */
    Detail::Bind<Abs>("abs", "Scalar Math"),
    Detail::Bind<Acos>("acos", "Scalar Math"),
    Detail::Bind<Asin>("asin", "Scalar Math"),
    Detail::Bind<Atan>("atan", "Scalar Math"),
    Detail::Bind<static_cast<Value (*)(Value, Value)>(Atan2)>("atan2", "Scalar Math"),
    {"bit_count", "Scalar Math", 1, [](std::span<const Value> a) {
        return Integer(IntegerType::I32, BitCount(a[0]));
    }},
    Detail::Bind<Cbrt>("cbrt", "Scalar Math"),
    Detail::Bind<Ceil>("ceil", "Scalar Math"),
    {"clamp",
     "Scalar Math", 3,
     [](std::span<const Value> a) {
        return Min(Max(a[1], a[0]), a[2]);
    }},
    Detail::Bind<CopySign>("copysign", "Scalar Math"),
    Detail::Bind<Cos>("cos", "Scalar Math"),
    Detail::Bind<Cosh>("cosh", "Scalar Math"),
    Detail::Bind<Degrees>("degrees", "Scalar Math"),
    Detail::Bind<Erf>("erf", "Scalar Math"),
    Detail::Bind<Erfc>("erfc", "Scalar Math"),
    Detail::Bind<ErfcInv>("erfcinv", "Scalar Math"),
    Detail::Bind<ErfInv>("erfinv", "Scalar Math"),
    Detail::Bind<Exp>("exp", "Scalar Math"),
    Detail::Bind<Floor>("floor", "Scalar Math"),
    Detail::Bind<Frac>("frac", "Scalar Math"),
    Detail::Bind<IsFinite>("isfinite", "Scalar Math"),
    Detail::Bind<IsInf>("isinf", "Scalar Math"),
    Detail::Bind<IsNan>("isnan", "Scalar Math"),
    Detail::Bind<Log>("log", "Scalar Math"),
    Detail::Bind<Log10>("log10", "Scalar Math"),
    Detail::Bind<Log2>("log2", "Scalar Math"),
    Detail::Bind<static_cast<Value (*)(Value, Value)>(Max)>("max", "Scalar Math"),
    Detail::Bind<static_cast<Value (*)(Value, Value)>(Min)>("min", "Scalar Math"),
    Detail::Bind<Nonzero>("nonzero", "Scalar Math"),
    Detail::Bind<static_cast<Value (*)(Value, Value)>(Pow)>("pow", "Scalar Math"),
    Detail::Bind<Radians>("radians", "Scalar Math"),
    Detail::Bind<Rint>("rint", "Scalar Math"),
    Detail::Bind<Round>("round", "Scalar Math"),
    Detail::Bind<Sign>("sign", "Scalar Math"),
    Detail::Bind<Sin>("sin", "Scalar Math"),
    Detail::Bind<Sinh>("sinh", "Scalar Math"),
    Detail::Bind<Sqrt>("sqrt", "Scalar Math"),
    Detail::Bind<Step>("step", "Scalar Math"),
    Detail::Bind<Tan>("tan", "Scalar Math"),
    Detail::Bind<Tanh>("tanh", "Scalar Math"),
    Detail::Bind<Trunc>("trunc", "Scalar Math"),
    Detail::Bind<ScalarIdentity>("value", "Scalar Math"),

    /*
     * Spatial Math.
     */
    Detail::Bind<SpatialAdjoint>("spatial_adjoint", "Spatial Math"),
    Detail::Bind<+[](const SpatialVector& v) -> Vector3 { return v.bottom_; }
    >(
        "spatial_bottom",
        "Spatial Math"),
    Detail::Bind<SpatialCross>("spatial_cross", "Spatial Math"),
    Detail::Bind<SpatialCrossDual>("spatial_cross_dual", "Spatial Math"),
    Detail::Bind<SpatialDot>("spatial_dot", "Spatial Math"),
    Detail::Bind<+[](const SpatialVector& v) -> Vector3 { return v.top_; }
    >(
        "spatial_top",
        "Spatial Math"),
    Detail::Bind<+[](const Vector3& a, const Vector3& b) { return SpatialVector{a, b}; }
    >(
        "spatial_vector",
        "Spatial Math"),
    Detail::Bind<TransformTwist>("transform_twist", "Spatial Math"),
    Detail::Bind<TransformWrench>("transform_wrench", "Spatial Math"),
    Detail::Bind<VelocityAtPoint>("velocity_at_point", "Spatial Math"),

    /*
     * Transformations.
     */
    Detail::Bind<TransformCompose>("transform_compose", "Transformations"),
    Detail::Bind<TransformDecompose>("transform_decompose", "Transformations"),
    Detail::Bind<TransformFromMatrix>("transform_from_matrix", "Transformations"),
    Detail::Bind<+[](const Transform& pose) -> Quaternion { return pose.rotation_; }
    >(
        "transform_get_rotation",
        "Transformations"),
    Detail::Bind<+[](const Transform& pose) -> Vector3 { return pose.translation_; }
    >(
        "transform_get_translation",
        "Transformations"),
    Detail::Bind<TransformIdentity>("transform_identity", "Transformations"),
    Detail::Bind<TransformInverse>("transform_inverse", "Transformations"),
    Detail::Bind<static_cast<Transform (*)(const Transform&, const Transform&)>(operator*)>(
        "transform_multiply",
        "Transformations"),
    Detail::Bind<static_cast<Vector3 (*)(const Transform&, const Vector3&)>(TransformPoint)>("transform_point", "Transformations"),
    Detail::Bind<static_cast<Transform (*)(const Transform&, const Quaternion&)>(TransformSetRotation)>("transform_set_rotation", "Transformations"),
    Detail::Bind<static_cast<Transform (*)(const Transform&, const Vector3&)>(TransformSetTranslation)>("transform_set_translation", "Transformations"),
    Detail::Bind<TransformToMatrix>("transform_to_matrix", "Transformations"),
    Detail::Bind<static_cast<Vector3 (*)(const Transform&, const Vector3&)>(TransformVector)>("transform_vector", "Transformations"),
    Detail::Bind<+[](const Vector3& p, const Quaternion& q) { return Transform{p, q}; }
    >(
        "transformation",
        "Transformations"),

    /*
     * Vector Math.
     */
    Detail::Bind<ArgMax>("argmax", "Vector Math"),
    Detail::Bind<ArgMin>("argmin", "Vector Math"),
    Detail::Bind<Cross>("cross", "Vector Math"),
    Detail::Bind<CwDiv>("cw_div", "Vector Math"),
    Detail::Bind<CwMul>("cw_mul", "Vector Math"),
    Detail::Bind<DDot>("ddot", "Vector Math"),
    Detail::Bind<Determinant>("determinant", "Vector Math"),
    Detail::Bind<Diag>("diag", "Vector Math"),
    Detail::Bind<static_cast<Value (*)(const Vector3&, const Vector3&)>(Dot)>("dot", "Vector Math"),
    Detail::Bind<static_cast<EigenFactors (*)(const Matrix3&) >(Eig3)>("eig3", "Vector Math"),
    Detail::Bind<GetDiag>("get_diag", "Vector Math"),
    {"identity", "Vector Math", 1, nullptr, 0, IdentityComponents},
    Detail::Bind<Inverse>("inverse", "Vector Math"),
    Detail::Bind<Inverse>("inverse_approx", "Vector Math"),
    Detail::Bind<Length>("length", "Vector Math"),
    Detail::Bind<LengthSquared>("length_sq", "Vector Math"),
    Detail::Bind<+[](const Matrix3& m) { return m; }
    >("matrix", "Vector Math"),
    Detail::Bind<MatrixFromColumns>("matrix_from_cols", "Vector Math"),
    Detail::Bind<+[](const Vector3& a, const Vector3& b, const Vector3& c) -> Matrix3 {
        return {a, b, c};
     }
    >("matrix_from_rows", "Vector Math"),
    Detail::Bind<NormHuber>("norm_huber", "Vector Math"),
    Detail::Bind<NormL1>("norm_l1", "Vector Math"),
    Detail::Bind<Length>("norm_l2", "Vector Math"),
    Detail::Bind<NormPseudoHuber>("norm_pseudo_huber", "Vector Math"),
    Detail::Bind<static_cast<Vector3 (*)(const Vector3&)>(Normalize)>("normalize", "Vector Math"),
    Detail::Bind<Outer>("outer", "Vector Math"),
    Detail::Bind<static_cast<QrFactors (*)(const Matrix3&) >(Qr3)>("qr3", "Vector Math"),
    Detail::Bind<Skew>("skew", "Vector Math"),
    Detail::Bind<SmoothNormalize>("smooth_normalize", "Vector Math"),
    Detail::Bind<static_cast<Svd2Factors (*)(const Matrix2&) >(Svd2)>("svd2", "Vector Math"),
    Detail::Bind<static_cast<Svd3Factors (*)(const Matrix3&) >(Svd3)>("svd3", "Vector Math"),
    Detail::Bind<Trace>("trace", "Vector Math"),
    Detail::Bind<Transpose>("transpose", "Vector Math"),
    Detail::Bind<MakeVector>("vector", "Vector Math"),
};

}  // namespace

/**
 * @brief Check the number of flattened operands before invoking the adapter.
 * @param count Number of input values.
 * @return Whether an overload can accept this count.
 */
bool Builtin::Accepts(std::size_t count) const noexcept {
    return count == arity_ || (alternate_arity_ && count == alternate_arity_) ||
           (arity_step_ && arity_ < count && count <= maximum_arity_ &&
            (count - arity_) % arity_step_ == 0);
}

/**
 * @brief Inspect the Warp 1.20.1 kernel inventory without creating nodes.
 * @return Static descriptors, including documented aliases.
 */
std::span<const Builtin> Builtins() noexcept {
    return kBuiltins;
}

/**
 * @brief Look up a kernel name independently of execution support.
 * @param name Unqualified Warp name.
 * @return Static descriptor or null for an unknown name.
 */
const Builtin* Find(std::string_view name) noexcept {
    const auto found = std::ranges::find(kBuiltins, name, &Builtin::name_);
    return found == std::end(kBuiltins) ? nullptr : found;
}

/**
 * @brief Expand one supported single-result overload into portable nodes.
 * @param name Unqualified Warp name.
 * @param args Ordered arguments. The typed graph validates operand kinds.
 * @return A scalar, shaped vector, matrix or opaque cursor scoped to the active recording.
 * @throws std::logic_error For an unknown, unsupported or mismatched overload.
 */
Value Apply(std::string_view name, std::span<const Value> args) {
    const auto* entry = Find(name);
    if (!entry) {
        throw std::invalid_argument("Unknown Warp operation: " + std::string(name));
    }
    if (!entry->removed_.empty()) {
        throw std::invalid_argument(std::string(entry->removed_));
    }
    if (const auto result = XOS::Parallix::Detail::TryLinear(name, args)) {
        return *result;
    }
    if (!entry->expand_) {
        throw std::invalid_argument("No single-result lowering for warp." + std::string(name));
    }
    if (!entry->Accepts(args.size())) {
        throw std::invalid_argument("Wrong arity for warp." + std::string(name));
    }
    return entry->expand_(args);
}

/**
 * @brief Expand a supported function once, preserving state updates.
 * @param name Unqualified Warp function name.
 * @param args Ordered operands from the current recording.
 * @return Row-major components for shaped results, a single scalar or an empty list for void.
 * @throws std::logic_error For an unknown, unsupported or mismatched overload.
 */
std::vector<Value> ApplyComponents(std::string_view name, std::span<const Value> args) {
    const auto* entry = Find(name);
    /*
     * Shape-aware constructors return one graph handle to Apply. Unpack
     * only at this boundary for callers requesting flat component lists.
     */
    namespace Graph   = XOS::Parallix::Detail;
    const auto unpack = [](Value value) {
        return Graph::IsLinear(value) ? Graph::ReadLinear(value)->elements_ : std::vector{value};
    };
    if (!entry || !entry->removed_.empty() || !entry->components_) {
        return unpack(Apply(name, args));
    }
    if (const auto result = Graph::TryLinear(name, args)) {
        return unpack(*result);
    }

    /*
     * Reuse the fixed-size factorization kernels after checking both
     * dimensions. Equal element counts alone do not imply a square input.
     */
    if (args.size() == 1 && Graph::IsLinear(args.front()) &&
        (name == "svd2" || name == "svd3" || name == "eig3" || name == "qr3")) {
        const auto input = Graph::ReadLinear(args.front());
        const auto size  = name == "svd2" ? 2u : 3u;
        if (input->rows_ != size || input->columns_ != size) {
            throw std::invalid_argument("Unexpected matrix shape for decomposition");
        }
        const auto flatten = [](const auto& parts) {
            std::vector<Value> out;
            const auto         append = [&](Value part) {
                const auto data = Graph::ReadLinear(part);
                out.insert(out.end(), data->elements_.begin(), data->elements_.end());
            };
            std::apply([&](auto... v) { (append(v), ...); }, parts);
            return out;
        };
        if (name == "svd2") {
            return flatten(Svd2(args.front()));
        }
        if (name == "svd3") {
            return flatten(Svd3(args.front()));
        }
        return name == "qr3" ? flatten(Qr3(args.front())) : flatten(Eig3(args.front()));
    }
    if (!entry->Accepts(args.size())) {
        throw std::invalid_argument("Wrong arity for warp." + std::string(name));
    }
    return entry->components_(args);
}

/**
 * @brief Resolve a call with an explicit result count, including Warp tid unpacking.
 * @param name Unqualified Warp name.
 * @param args Ordered input handles. The tid overload takes no operands.
 * @param results Number of requested results, one through four for tid.
 * @return Leading logical coordinates for tid or the checked component list.
 * @throws std::logic_error For invalid operands, recording scope or result count.
 */
std::vector<Value>
ApplyComponents(std::string_view name, std::span<const Value> args, std::size_t results) {
    /*
     * Resolve tid by return arity before evaluating the flat one-result
     * adapter. Other calls keep their regular component expansion.
     */
    if (name == "tid") {
        if (!args.empty() || results < 1 || results > 4) {
            throw std::invalid_argument("Expected tid with one to four results and no operands");
        }
        std::vector<Value> axes(results);
        ThreadCoordinates(axes);
        return axes;
    }
    auto values = ApplyComponents(name, args);
    if (values.size() != results) {
        throw std::invalid_argument("Wrong result count for warp." + std::string(name));
    }
    return values;
}

}  // namespace XOS::Parallix::Warp
