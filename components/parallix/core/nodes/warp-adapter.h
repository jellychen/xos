/**
 * @file warp-adapter.h
 * @brief Derive component bindings from typed C++ kernel operations.
 */

#ifndef PARALLIX_CORE_NODES_WARP_ADAPTER_H
#define PARALLIX_CORE_NODES_WARP_ADAPTER_H

#include "decompose.h"
#include "hash-grid.h"
#include "query.h"
#include "spatial.h"
#include "vector2.h"
#include "volume.h"
#include "warp.h"
#include "../ir/recording.h"

#include <concepts>
#include <optional>
#include <stdexcept>
#include <tuple>
#include <type_traits>

namespace XOS::Parallix::Warp::Detail {

/**
 * @brief Identify traversal objects that must stay in the recording's private storage.
 */
template <typename T>
concept Cursor =
    std::same_as<T, BvhQuery> || std::same_as<T, GridQuery> || std::same_as<T, TileQuery>;

/**
 * @brief Count flattened arguments independently of C++ object padding.
 * @return Scalar slots consumed by a supported operand type.
 */
template <typename T>
consteval std::size_t Width() {
    if constexpr (Cursor<T> || std::same_as<T, Value> || std::same_as<T, std::optional<Value>>) {
        return 1;
    } else if constexpr (std::same_as<T, Vector2> || std::same_as<T, std::array<Value, 2>>) {
        return 2;
    } else if constexpr (std::same_as<T, Matrix2>) {
        return 4;
    } else if constexpr (std::same_as<T, QrFactors>) {
        return 18;
    } else if constexpr (std::same_as<T, EigenFactors>) {
        return 12;
    } else if constexpr (std::same_as<T, Svd2Factors>) {
        return 10;
    } else if constexpr (std::same_as<T, Svd3Factors>) {
        return 21;
    } else if constexpr (std::same_as<T, std::array<Value, 3>>) {
        return 3;
    } else if constexpr (std::same_as<T, Matrix4>) {
        return 16;
    } else if constexpr (std::same_as<T, SpatialMatrix>) {
        return 36;
    } else if constexpr (std::same_as<T, AxisAngle>) {
        return 4;
    } else if constexpr (std::same_as<T, AffineParts>) {
        return 10;
    } else if constexpr (std::same_as<T, MeshView>) {
        return 3;
    } else if constexpr (std::same_as<T, VolumeSample>) {
        return 4;
    } else if constexpr (std::same_as<T, MeshPoint>) {
        return 5;
    } else if constexpr (std::same_as<T, RayHit>) {
        return 9;
    } else if constexpr (std::same_as<T, Vector3>) {
        return 3;
    } else if constexpr (std::same_as<T, Quaternion>) {
        return 4;
    } else if constexpr (std::same_as<T, SpatialVector>) {
        return 6;
    } else if constexpr (std::same_as<T, Transform>) {
        return 7;
    } else {
        static_assert(std::same_as<T, Matrix3>);
        return 9;
    }
}

/**
 * @brief Consume a typed operand from a checked flat component list.
 * @param source Remaining arguments, advanced by the consumed width.
 * @return Graph operand with the expected layout.
 * @throws std::logic_error For non-float components or invalid handles.
 */
template <typename T>
T Take(std::span<const Value>& source) {
    if constexpr (Cursor<T>) {
        return XOS::Parallix::Detail::Recording::Current().Recall<T>(Take<Value>(source));
    } else if constexpr (std::same_as<T, std::optional<Value>>) {
        return source.empty() ? std::nullopt : std::optional{Take<Value>(source)};
    } else if constexpr (std::same_as<T, Value>) {
        const auto value = source.front();
        source           = source.subspan(1);
        return value;
    } else if constexpr (std::same_as<T, Matrix4> || std::same_as<T, Matrix2>) {
        T matrix{};
        for (auto& row : matrix) {
            for (auto& component : row) {
                component = Take<Value>(source);
                if (XOS::Parallix::Detail::Recording::Current().Resolve(component).type_ != "f32") {
                    throw std::logic_error("Matrix requires f32 components");
                }
            }
        }
        return matrix;
    } else if constexpr (std::same_as<T, Vector2>) {
        const auto& recording = XOS::Parallix::Detail::Recording::Current();
        if (recording.Resolve(source[0]).type_ != "f32" ||
            recording.Resolve(source[1]).type_ != "f32") {
            throw std::logic_error("Vector2 requires f32 components");
        }
        const Vector2 result{source[0], source[1]};
        source = source.subspan(2);
        return result;
    } else if constexpr (std::same_as<T, Vector3>) {
        const auto result = MakeVector(source[0], source[1], source[2]);
        source            = source.subspan(3);
        return result;
    } else if constexpr (std::same_as<T, Quaternion>) {
        const auto xyz = Take<Vector3>(source);
        const auto w   = Take<Value>(source);
        if (XOS::Parallix::Detail::Recording::Current().Resolve(w).type_ != "f32") {
            throw std::logic_error("Quaternion requires an f32 real component");
        }
        return {xyz, w};
    } else if constexpr (std::same_as<T, Transform>) {
        return {Take<Vector3>(source), Take<Quaternion>(source)};
    } else if constexpr (std::same_as<T, SpatialVector>) {
        return {Take<Vector3>(source), Take<Vector3>(source)};
    } else {
        static_assert(std::same_as<T, Matrix3>);
        return {Take<Vector3>(source), Take<Vector3>(source), Take<Vector3>(source)};
    }
}

/**
 * @brief Write an aggregate result in Warp component order.
 * @param out Destination with space reserved for the complete result.
 * @param value Typed result from one expansion.
 */
template <typename T>
void Append(std::vector<Value>& out, const T& value) {
    if constexpr (std::same_as<T, Vector2>) {
        out.insert(out.end(), {value.x_, value.y_});
    } else if constexpr (
        std::same_as<T, std::array<Value, 2>> || std::same_as<T, std::array<Value, 3>>) {
        out.insert(out.end(), value.begin(), value.end());
    } else if constexpr (std::same_as<T, Vector3>) {
        out.insert(out.end(), {value.x_, value.y_, value.z_});
    } else if constexpr (
        std::same_as<T, Matrix2> || std::same_as<T, Matrix4> || std::same_as<T, SpatialMatrix>) {
        for (const auto& row : value) {
            out.insert(out.end(), row.begin(), row.end());
        }
    } else if constexpr (std::same_as<T, AxisAngle>) {
        Append(out, value.first);
        out.push_back(value.second);
    } else if constexpr (
        std::same_as<T, AffineParts> || std::same_as<T, QrFactors> ||
        std::same_as<T, EigenFactors> || std::same_as<T, Svd2Factors> ||
        std::same_as<T, Svd3Factors>) {
        std::apply([&](const auto&... part) { (Append(out, part), ...); }, value);
    } else if constexpr (std::same_as<T, MeshView>) {
        out.insert(out.end(), {value.table_, value.face_count_, value.point_count_});
    } else if constexpr (std::same_as<T, VolumeSample>) {
        out.push_back(value.first);
        Append(out, value.second);
    } else if constexpr (std::same_as<T, MeshPoint>) {
        out.insert(
            out.end(),
            {value.hit_,
             value.sign_,
             Select(value.hit_, value.face_, UInt(0)),
             value.u_,
             value.v_});
    } else if constexpr (std::same_as<T, RayHit>) {
        out.insert(
            out.end(),
            {value.hit_,
             value.sign_,
             Select(value.hit_, value.face_, UInt(0)),
             Select(value.hit_, value.t_, Constant(0)),
             value.u_,
             value.v_});
        Append(out, value.normal_);
    } else if constexpr (std::same_as<T, Quaternion>) {
        Append(out, value.xyz_);
        out.push_back(value.w_);
    } else if constexpr (std::same_as<T, Transform>) {
        Append(out, value.translation_);
        Append(out, value.rotation_);
    } else if constexpr (std::same_as<T, SpatialVector>) {
        Append(out, value.top_);
        Append(out, value.bottom_);
    } else {
        static_assert(std::same_as<T, Matrix3>);
        Append(out, value.x_);
        Append(out, value.y_);
        Append(out, value.z_);
    }
}

/**
 * @brief Adapt a typed free function without runtime type dispatch.
 * @param name Warp kernel name.
 * @param group Reference category.
 * @return Scalar or aggregate expansion with a compile-time argument count.
 */
template <auto Operation>
consteval Builtin Bind(std::string_view name, std::string_view group) {
    return [=]<typename R, typename... Args>(R (*)(Args...)) {
        /*
         * Only a trailing argument can be omitted. Its presence changes
         * graph construction, never the runtime parameter layout.
         */
        constexpr auto optional =
            (std::same_as<std::remove_cvref_t<Args>, std::optional<Value>> || ...);
        if constexpr (optional) {
            using Last = std::tuple_element_t<sizeof...(Args) - 1, std::tuple<Args...>>;
            static_assert(std::same_as<Last, std::optional<Value>>);
        }
        constexpr auto width = (std::size_t{} + ... + Width<std::remove_cvref_t<Args>>());
        /*
         * List initialization sequences the reads. Passing Take calls directly
         * as function arguments would allow the compiler to reverse them.
         */
        constexpr auto required    = width - std::size_t(optional);
        constexpr auto alternative = optional ? width : 0;
        constexpr auto expand      = [](std::span<const Value> args) {
            if (args.size() != required && args.size() != width) {
                throw std::invalid_argument("Wrong component count");
            }
            const auto values = std::tuple{Take<std::remove_cvref_t<Args>>(args)...};
            if constexpr (std::is_void_v<R>) {
                std::apply(Operation, values);
                return std::vector<Value>{};
            } else {
                const auto result = std::apply(Operation, values);
                if constexpr (std::same_as<R, TileQuery>) {
                    return XOS::Parallix::Detail::Recording::Current().Keep(result, result.valid_);
                } else if constexpr (Cursor<R>) {
                    return XOS::Parallix::Detail::Recording::Current().Keep(result, result.cursor_);
                } else if constexpr (std::same_as<R, Value>) {
                    return result;
                } else {
                    std::vector<Value> components;
                    components.reserve(Width<R>());
                    Append(components, result);
                    return components;
                }
            }
        };
        if constexpr (Cursor<R> || std::same_as<R, Value>) {
            return Builtin{name, group, required, expand, alternative};
        } else {
            return Builtin{name, group, required, nullptr, alternative, expand};
        }
    }(Operation);
}

}  // namespace XOS::Parallix::Warp::Detail

#endif
