#pragma once
#include "operation.h"
#include <algorithm>
#include <cstdint>
#include <numeric>
#include <optional>
#include <stop_token>

namespace XOS::Sr3d::Detail {
// Snapshot of a pointer edit. A release can arrive before the kernel returns.
struct SurfaceDrag {
    double anchor_{};
    bool   second_{}, symmetric_{};
    int    bound_{};

    // Keep the original section for one capture. Positive travel stays on
    // that side, negative travel crosses the sharp edge into the other law.
    struct Contacts {
        SurfaceTool start_;
        double degrees_{};
        double ratio_{1.};
        bool operator==(const Contacts&) const = default;
    };
    std::optional<Contacts> contacts_{};
    enum class Parameter { DISTANCE, DRAFT, WALL };
    Parameter parameter_{};

    bool Beyond(double value) const {
        return bound_ && (value - anchor_) * bound_ >= 0;
    }

    bool Matches(const SurfaceOperation& request, const SurfaceOperation& current, double limit)
        const {
        auto comparable = request;
        Apply(comparable, Value(current));
        return comparable == current && (Value(current) - limit) * (Value(request) - limit) >= 0.;
    }

    bool operator==(const SurfaceDrag&) const = default;

    // Hard parameter domains in thousandths, before the model-dependent search.
    // A signed blend ball crosses zero to change law and bypasses these bounds.
    static int Constrain(SurfaceTool tool, bool second, int ticks) {
        using T = SurfaceTool;
        switch (tool) {
        case T::BOX:
        case T::CYLINDER:
        case T::BALL:
        case T::PATCH:
        case T::TUBE:
        case T::DISK:
        case T::SCALE:
        case T::BORE:
        case T::CORNER:
        case T::VARIABLE:
        case T::G2:
        case T::CHORD:
        case T::CONIC:
        case T::ASYMMETRIC:
        case T::CHAMFER: return std::max(1, ticks);
        case T::ANGLED: return second ? std::clamp(ticks, 1, 89999) : std::max(1, ticks);
        case T::DRAFT: return std::clamp(ticks, -89999, 89999);
        case T::WEIGHT: return std::clamp(ticks, 1, 100000);
        case T::SPLIT_U:
        case T::SPLIT_V:
        case T::INSERT_U:
        case T::INSERT_V: return std::clamp(ticks, 1, 99999);
        default: return ticks;
        }
    }

    static bool Supports(SurfaceTool tool) {
        using T = SurfaceTool;
        switch (tool) {
        case T::ROUND:
        case T::CHAMFER:
        case T::ANGLED:
        case T::CONIC:
        case T::ASYMMETRIC:
        case T::VARIABLE:
        case T::G2:
        case T::CHORD:
        case T::CORNER:
        case T::PUSH:
        case T::THICKEN:
        case T::SHELL:
        case T::BORE:
        case T::SLICE:
        case T::DRAFT:
        case T::OFFSET_CURVE:
        case T::EXTRUDE:
        case T::SPLIT_U:
        case T::SPLIT_V:
        case T::INSERT_U:
        case T::INSERT_V:
        case T::WEIGHT:
        case T::BOX:
        case T::CYLINDER:
        case T::BALL:
        case T::PATCH:
        case T::TUBE:
        case T::DISK:
        case T::SCALE:      return true;
        default:            return false;
        }
    }

    double Value(const SurfaceOperation& op) const {
        if (parameter_ == Parameter::WALL) return op.extrude_wall_;
        if (parameter_ == Parameter::DRAFT) return op.extrude_draft_;
        if (contacts_ && op.tool_ != contacts_->start_) return -op.amount_;
        return second_ ? op.secondary_ : op.amount_;
    }

    void Apply(SurfaceOperation& op, double value) const {
        if (parameter_ == Parameter::WALL) {
            op.extrude_wall_ = value;
            return;
        }
        if (parameter_ == Parameter::DRAFT) {
            op.extrude_draft_ = value;
            return;
        }
        if (contacts_) {
            using T = SurfaceTool;
            const auto& grip = *contacts_;
            op.tool_ = value >= 0. ? grip.start_
                     : grip.start_ == T::CONIC ? T::ASYMMETRIC : T::CONIC;
            op.amount_ = std::abs(value);
            op.secondary_ = op.tool_ == T::ANGLED ? grip.degrees_ : op.amount_ * grip.ratio_;
            return;
        }
        (second_ ? op.secondary_ : op.amount_) = value;
        if (symmetric_) {
            op.secondary_ = op.amount_;
        }
    }

    // Only called after a failed exact evaluation. Retain the actual successful
    // snapshot, so the displayed dimension and committed topology always agree.
    template <class Evaluate>
    auto Recover(SurfaceOperation op, Evaluate evaluate, std::stop_token stop = {}) const {
        using Result = decltype(evaluate(op));
        std::pair<Result, std::optional<double>> best{};
        const double                             target = Value(op);
        int64_t                                  bad    = std::llround(target * 1000.);
        int64_t                                  good   = std::llround(anchor_ * 1000.);
        // Signed fillets cross through zero into a different feature (chamfer).
        if (target * anchor_ < 0 &&
            (op.tool_ == SurfaceTool::OFFSET_CURVE || contacts_ || op.tool_ == SurfaceTool::ROUND ||
             op.tool_ == SurfaceTool::CHAMFER)) {
            good = 0;
        }
        auto probe = [&](double v) {
            Apply(op, v);
            if (auto candidate = evaluate(op)) {
                best = {std::move(candidate), v};
                return true;
            }
            return false;
        };
        while (!stop.stop_requested() && std::abs(bad - good) > 1) {
            const auto mid = std::midpoint(good, bad);
            if (probe(mid * .001)) {
                good = mid;
            } else {
                bad = mid;
            }
        }
        if (!best.first && !stop.stop_requested() && anchor_ != target) {
            probe(anchor_);
        }
        return best;
    }
};
}
