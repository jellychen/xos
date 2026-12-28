/** @file tools.h
 * @brief Share the contextual tool list between keyboard and visible controls.
 */
#ifndef APP_SR3D_COMPONENTS_MODULE_SURFACE_TOOLS_H
#define APP_SR3D_COMPONENTS_MODULE_SURFACE_TOOLS_H
#include "m.h"
#include <algorithm>
#include <array>

namespace XOS::Sr3d::Detail {
inline std::vector<SurfaceTool>
SurfaceTools(const SurfaceModel& model, const SurfaceOperation& op, size_t pickedEdges = 0) {
    using T = SurfaceTool;
    using D = SurfaceDomain;
    if (op.FromCurve()) {
        return {T::EXTRUDE};
    }
    if (op.plane_ || op.CurveEdit() || op.cut_) {
        return {};
    }
    if (op.ids_.empty() && (op.piece_ == 0 || op.piece_ < model.pieces_.size())) {
        return {T::BOX, T::CYLINDER, T::BALL, T::PATCH, T::TUBE, T::DISK};
    }
    if (op.piece_ >= model.pieces_.size()) return {};
    const auto kind = model.pieces_[op.piece_].kind_;
    if (op.domain_ == D::BODY) {
        if (op.ids_.size() >= 2 && std::ranges::all_of(op.ids_, [&](auto id) {
                return id < model.pieces_.size() && model.pieces_[id].kind_ == SurfaceKind::SOLID;
            })) {
            return {T::UNION, T::CUT, T::INTERSECT};
        }
        if (op.ids_.size() == 1) {
            std::vector<T> out{T::MOVE};
            if (kind != SurfaceKind::DISK) {
                out.insert(out.end(), {T::ROTATE, T::SCALE});
            }
            out.push_back(T::COPY);
            if (kind == SurfaceKind::SOLID) {
                out.insert(
                    out.end(), {T::MIRROR, T::SLICE, T::BORE, T::LINEAR_ARRAY, T::RADIAL_ARRAY});
            }
            if (model.pieces_.size() > 1) {
                out.push_back(T::DELETE_PIECE);
            }
            return out;
        }
        return {};
    }
    if (kind == SurfaceKind::PATCH) {
        if (op.domain_ == D::POINT) {
            return {T::MOVE, T::WEIGHT};
        }
        return {
            T::MOVE,
            T::ROTATE,
            T::SCALE,
            T::INSERT_U,
            T::INSERT_V,
            T::REVERSE,
            T::SPLIT_U,
            T::SPLIT_V,
            T::DEGREE_U,
            T::DEGREE_V};
    }
    if (kind == SurfaceKind::DISK) {
        return {T::THICKEN};
    }
    if (op.domain_ == D::EDGE) {
        // Tangent propagation belongs only to the fillet/chamfer preview.
        const auto count = pickedEdges ? pickedEdges : op.ids_.size();
        if (count == 1) {
            return {
                T::ROUND,
                T::CHAMFER,
                T::G2,
                T::EXTRUDE,
                T::REVOLVE,
                T::VARIABLE,
                T::ASYMMETRIC,
                T::CHORD,
                T::ANGLED,
                T::CONIC};
        }
        if (count == 2) {
            return {
                T::ROUND,
                T::CHAMFER,
                T::G2,
                T::RULED,
                T::SWEEP,
                T::ASYMMETRIC,
                T::CHORD,
                T::ANGLED,
                T::CONIC};
        }
        return {T::ROUND, T::CHAMFER, T::G2, T::ASYMMETRIC, T::CHORD, T::ANGLED, T::CONIC};
    }
    if (op.domain_ == D::POINT) {
        return {T::CORNER};
    }
    if (op.ids_.size() > 1) {
        const auto& planes = model.pieces_[op.piece_].planes_;
        if (op.domain_ == D::FACE && std::ranges::all_of(op.ids_, [&](auto id) {
                return id < planes.size() && planes[id].has_value();
            })) return {T::PUSH, T::EXTRUDE, T::SHELL, T::DRAFT};
        return {T::PUSH, T::SHELL, T::DRAFT};
    }
    const auto& planes = model.pieces_[op.piece_].planes_;
    if (op.domain_ == D::FACE && op.ids_.front() < planes.size() && planes[op.ids_.front()]) {
        return {
            T::PUSH,
            T::EXTRUDE,
            T::RECTANGLE,
            T::CIRCLE,
            T::HEXAGON,
            T::SHELL,
            T::DRAFT,
            T::MOVE,
            T::ROTATE,
            T::LINE,
            T::SPLINE,
            T::SPIRAL,
            T::CENTER_CIRCLE,
            T::DIAMETER_CIRCLE,
            T::THREE_CIRCLE,
            T::CENTER_ARC,
            T::THREE_ARC};
    }
    return {T::PUSH, T::SHELL, T::MOVE, T::ROTATE, T::DRAFT};
}

inline constexpr std::array SurfaceKeywords{
    "PUSH FACE OFFSET FACE E TUILA",
    "FILLET ROUND B YUANJIAO",
    "G2 FILLET",
    "HOLLOW SHELL CHOUKE",
    "CORNER BEVEL",
    "MOVE TRANSLATE G YIDONG",
    "ROTATE R XUANZHUAN",
    "SCALE S SUOFANG",
    "THICKEN JIAHOU",
    "UNION BOOLEAN BINGJI",
    "CUT DIFFERENCE BOOLEAN CHAJI",
    "INTERSECTION BOOLEAN JIAOJI",
    "INSERT KNOT U",
    "INSERT KNOT V",
    "REVERSE NORMAL",
    "CHAMFER BEVEL DAOJIAO",
    "DUPLICATE COPY FUZHI",
    "MIRROR JINGXIANG",
    "CUT CUTTER SECTION SPLIT BODY SLICE FENGE",
    "HOLE BORE KONG",
    "EXTRUDE JICHU",
    "REVOLVE XUANZHUAN",
    "RULED LOFT",
    "SWEEP SAOLUE",
    "WEIGHT QUANZHONG",
    "SPLIT U",
    "SPLIT V",
    "RAISE DEGREE U ELEVATE U",
    "RAISE DEGREE V ELEVATE V",
    "REMOVE DELETE SHANCHU",
    "DRAFT FACE BAMO",
    "VARIABLE RADIUS",
    "ASYMMETRIC BEVEL",
    "RECTANGULAR ARRAY LINEAR ARRAY ZHENLIE",
    "RADIAL ARRAY HUANXING",
    "BOX CUBE",
    "CYLINDER",
    "SPHERE BALL",
    "PLANE NURBS PATCH",
    "TUBE",
    "CIRCLE DISK",
    "CORNER RECTANGLE SKETCH JU XING JUXING D",
    "CIRCULAR FEATURE CIRCLE HOLE SKETCH YUANKONG",
    "HEXAGON POLYGON SKETCH",
    "CHORD FILLET",
    "ANGLE CHAMFER BEVEL",
    "LINE POLYLINE",
    "CURVE SPLINE",
    "SPIRAL",
    "BRIDGE CURVE",
    "TRIM",
    "SPLIT SEGMENT",
    "MOVE CONTROL POINT",
    "CENTER CIRCLE YUANXIN YUAN",
    "TWO POINT CIRCLE DIAMETER LIANGDIANYUAN",
    "THREE POINT CIRCLE SANDIANYUAN",
    "CENTER POINT ARC YUANXINHU",
    "THREE POINT ARC SANDIANHU",
    "TANGENT ARC XIANGQIEHU",
    "TWO DISTANCE FILLET CONIC ELLIPTICAL ROUND", "JOIN CURVES", "UNJOIN CURVE", "OFFSET CURVE", "REBUILD CURVE"};
static_assert(SurfaceKeywords.size() == size_t(SurfaceTool::REBUILD_CURVE) + 1);

inline std::vector<SurfaceTool> SurfaceMatches(
    const SurfaceModel& model,
    const SurfaceDraft& draft) {
    auto tools = SurfaceTools(model, draft.op_, draft.seeds_.size());
    if (!draft.Active() && !draft.pending_ && !draft.matching_) {
        using T = SurfaceTool;
        for (auto tool :
             {T::CENTER_CIRCLE,
              T::DIAMETER_CIRCLE,
              T::THREE_CIRCLE,
              T::CENTER_ARC,
              T::THREE_ARC,
              T::CIRCLE,
              T::RECTANGLE,
              T::HEXAGON,
              T::LINE,
              T::SPLINE,
              T::SPIRAL,
              T::BOX,
              T::CYLINDER,
              T::BALL,
              T::PATCH,
              T::TUBE,
              T::DISK,
              T::UNION,
              T::SLICE,
              T::LINEAR_ARRAY,
              T::RADIAL_ARRAY}) {
            if (std::ranges::find(tools, tool) == tools.end()) {
                tools.push_back(tool);
            }
        }
    }
    if (!draft.Active() && !draft.pending_ && !model.curves_.empty()) {
        if ((!draft.Selected() || draft.curve_) &&
            std::ranges::find(tools, SurfaceTool::EXTRUDE) == tools.end()) {
            tools.push_back(SurfaceTool::EXTRUDE);
        }
        if (model.curves_.size() >= 2) {
            tools.push_back(SurfaceTool::BRIDGE);
        }
        tools.push_back(SurfaceTool::TANGENT_ARC);
        tools.push_back(SurfaceTool::TRIM);
        tools.push_back(SurfaceTool::SPLIT_CURVE);
    }
    std::erase_if(tools, [&](auto t) {
        return std::string_view(SurfaceKeywords[int(t)]).find(draft.query_) ==
               std::string_view::npos;
    });
    return tools;
}

inline bool UsesAxis(SurfaceTool t) {
    using T = SurfaceTool;
    return t == T::MOVE || t == T::ROTATE || (t >= T::COPY && t <= T::REVOLVE) || t == T::DRAFT ||
           (t >= T::LINEAR_ARRAY && t <= T::DISK);
}

inline bool IsAngle(SurfaceTool t) {
    return t == SurfaceTool::ROTATE || t == SurfaceTool::REVOLVE || t == SurfaceTool::DRAFT ||
           t == SurfaceTool::RADIAL_ARRAY;
}

inline bool IsPercentage(SurfaceTool t) {
    using T = SurfaceTool;
    return t == T::INSERT_U || t == T::INSERT_V || t == T::SPLIT_U || t == T::SPLIT_V;
}

inline bool IsBlend(SurfaceTool t) {
    using T = SurfaceTool;
    return t == T::ROUND || t == T::CHAMFER || t == T::G2 || t == T::CHORD || t == T::ANGLED ||
           t == T::ASYMMETRIC || t == T::CONIC;
}

// Explicit chamfers store positive setbacks in Solid. The shared fillet widget
// displays them on the negative side of the distance scale. Angles stay positive.
inline bool ChamferDistance(SurfaceTool t, bool second) {
    using T = SurfaceTool;
    return t == T::CHAMFER || t == T::ASYMMETRIC || (t == T::ANGLED && !second);
}

inline double SurfaceReadout(const SurfaceOperation& op, bool second) {
    if (second && op.TwoSided() && op.secondary_ != 0.) return -op.secondary_;
    const double value = second ? op.secondary_ : op.amount_;
    return ChamferDistance(op.tool_, second) && value != 0. ? -std::abs(value) : value;
}

inline std::optional<double> LinkedSetback(const SurfaceModel& model, const SurfaceOperation& op) {
    using T = SurfaceTool;
    if (op.tool_ == T::ANGLED) {
        if (!op.amount_) return 0.;
        if (auto other = ChamferParameter(model, op, T::ASYMMETRIC)) return -*other;
    } else if (op.tool_ == T::ROUND || op.tool_ == T::CHAMFER) {
        return SurfaceReadout(op, false);
    }
    return {};
}

inline std::optional<SurfaceTool>
BlendShortcut(const SurfaceDraft& draft, unsigned key, bool shift) {
    const auto& op = draft.op_;
    if (shift || op.domain_ != SurfaceDomain::EDGE || !IsBlend(op.tool_) || !draft.Selected()) {
        return {};
    }
    if (key == 'C') {
        return SurfaceTool::CHAMFER;
    }
    if (key == 'A') {
        return SurfaceTool::ANGLED;
    }
    if (key == 'D' && (op.tool_ == SurfaceTool::CHAMFER || op.tool_ == SurfaceTool::ANGLED ||
                       op.tool_ == SurfaceTool::ASYMMETRIC || op.amount_ < 0.)) {
        return SurfaceTool::ROUND;
    }
    return {};
}

inline std::string_view SurfaceUnit(SurfaceTool t) {
    using T = SurfaceTool;
    return IsAngle(t) ? "°" : t == T::SCALE || t == T::WEIGHT ? "×" : IsPercentage(t) ? "%" : "mm";
}
}
#endif
