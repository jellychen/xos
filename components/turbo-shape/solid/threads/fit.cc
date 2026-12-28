/**
 * @file fit.cc
 * @brief Matches nominal sizes and drilled bores in stable catalogue order.
 * @details C++20 adaptation of SolidCore thread geometry. See solid/NOTICE.
 */

#if defined(__clang__)
#pragma clang fp contract(off)
#endif

#include "fit.h"

#include "dimensions.h"
#include "drill.h"

#include <algorithm>
#include <cmath>
#include <limits>

namespace XOS::TS::Solid::Threads {

namespace {

/**
 * @brief Stores only the scalars needed by repeated fit queries.
 */
struct Candidate {
    /**
     * @brief Name borrowed from the catalogue or the optional extra thread.
     */
    std::string_view name_;
    /**
     * @brief Basic shaft and bore radii.
     */
    glm::dvec2 shaft_, hole_;
    /**
     * @brief Basic major diameter, pitch and preferred drill, all in millimetres.
     */
    double major_, pitch_, drill_;
    /**
     * @brief Supported sides, including the Rc mate of an R thread.
     */
    unsigned sides_;
};

/**
 * @brief Extracts the dimensions used for ranking.
 * @param t Size to measure.
 * @param name Borrowed designation.
 * @param sides Supported side mask.
 * @return Compact row without owned strings.
 */
Candidate Measure(const Specification& t, std::string_view name, unsigned sides) {
    return {name, t.shaft_, t.hole_, t.major_, t.pitch_, DefaultTapDrill(t).value_or(0.), sides};
}

/**
 * @brief Per-series candidate storage with a stable address for every row.
 */
using Lists = std::array<std::vector<Candidate>, std::size_t(Item::CUSTOM) + 1>;

/**
 * @brief Prepares reusable dimensions once, including the first mating pipe thread.
 * @return Rows indexed by catalogue series.
 */
Lists Build() {
    Lists lists;
    for (const auto& info : Items()) {
        auto& group = lists[std::size_t(info.item_)];
        group.reserve(info.sizes_.size());
        for (auto row : info.sizes_) {
            const auto  name = row.name_;
            std::string mate;
            if (info.item_ == Item::BSPT_R) {
                mate       = "Rc" + std::string(name.substr(1));
                row.name_  = mate;
                row.sides_ = 3;
            }
            if (auto spec = Detail::Resolve(info.item_, row, {}, 0., true)) {
                group.push_back(Measure(*spec, name, row.sides_));
            }
        }
    }
    return lists;
}

/**
 * @brief Collects same-family rows by increasing major and decreasing pitch.
 * @param lists Immutable measurements.
 * @param family Selected family.
 * @return Ordered references into the fit index.
 */
std::vector<const Candidate*> FamilyRows(const Lists& lists, Family family) {
    std::vector<const Candidate*> rows;
    for (const auto& info : Items()) {
        if (info.family_ == family && info.item_ != Item::CAMERA_FILTER) {
            for (const auto& row : lists[std::size_t(info.item_)]) {
                rows.push_back(&row);
            }
        }
    }
    std::stable_sort(rows.begin(), rows.end(), [](auto a, auto b) {
        return a->major_ == b->major_ ? a->pitch_ > b->pitch_ : a->major_ < b->major_;
    });
    return rows;
}

/**
 * @brief Scans the admissible envelope while preserving the first equal-distance size.
 * @param item Preferred series.
 * @param diameter Face diameter.
 * @param side Model side.
 * @param rule Selection rule.
 * @param extra Optional off-list or mating thread.
 * @return Best dimensions within the full radial range.
 */
std::optional<Candidate>
Select(Item item, double diameter, Side side, FitRule rule, const Specification* extra) {
    const auto* info = ItemInfo(item);
    if (!(diameter > 0. && std::isfinite(diameter)) || !info) {
        return {};
    }
    static const Lists lists  = Build();
    const bool         inside = side == Side::INTERNAL;
    const unsigned     mask   = inside ? 2 : 1;
    double lo = std::numeric_limits<double>::infinity(), hi = 0., best = lo, largest = 0.;
    std::optional<Candidate> result;
    auto                     consider = [&](const Candidate& row) {
        if (!(row.sides_ & mask)) {
            return;
        }
        const auto span = inside ? row.hole_ : row.shaft_;
        lo              = std::min(lo, 2. * span.x);
        hi              = std::max(hi, 2. * span.y);
        const bool exact =
            inside && rule == FitRule::NOMINAL && std::abs(row.major_ - diameter) <= 1.e-6;
        if (inside && !exact && row.drill_ <= 0.) {
            return;
        }
        const double delta = exact ? -1. : std::abs((inside ? row.drill_ : row.major_) - diameter);
        if (delta < best) {
            result = row;
            best   = delta;
        }
    };
    for (const auto& row : lists[std::size_t(item)]) {
        largest = std::max(largest, row.major_);
        consider(row);
    }
    if (diameter > largest && info->family_ != Family::NONE && item != Item::CAMERA_FILTER) {
        static const auto metric  = FamilyRows(lists, Family::ISO_METRIC);
        static const auto unified = FamilyRows(lists, Family::UNIFIED);
        double            last    = -1.;
        for (auto row : info->family_ == Family::ISO_METRIC ? metric : unified) {
            if (row->major_ > largest && row->major_ - last >= 1.e-9 && (row->sides_ & mask)) {
                consider(*row);
                last = row->major_;
            }
        }
    }
    if (extra) {
        consider(Measure(*extra, extra->name_, mask));
    }
    if (diameter < lo || diameter > hi) {
        return {};
    }
    return result;
}
}

/**
 * @brief Selects the first nearest admissible thread, including larger family sizes.
 * @param item Preferred series.
 * @param diameter Diameter of the model face in millimetres.
 * @param side Shaft or bore.
 * @param rule How to interpret a bore diameter.
 * @return Canonical designation or no fit beyond the radial envelope.
 */
std::optional<std::string> Fit(Item item, double diameter, Side side, FitRule rule) {
    auto row = Select(item, diameter, side, rule, nullptr);
    if (!row) {
        return {};
    }
    if (item == Item::BSPT_R && side == Side::INTERNAL) {
        return "Rc" + std::string(row->name_.substr(1));
    }
    return std::string(row->name_);
}

/**
 * @brief Tests direct pitch clearance and the nominal size fallback.
 * @param thread Resolved thread.
 * @param side Shaft or bore.
 * @param diameter Diameter of the model face in millimetres.
 * @return True for a compatible diameter.
 */
bool Fits(const Specification& thread, Side side, double diameter) {
    if (!(diameter > 0. && std::isfinite(diameter))) {
        return false;
    }
    const bool within = side == Side::EXTERNAL ? std::abs(diameter - thread.major_) <= thread.pitch_
                                               : (diameter >= 2. * thread.hole_.x - thread.pitch_ &&
                                                  diameter <= 2. * thread.hole_.y + thread.pitch_);
    if (within) {
        return true;
    }
    auto row = Select(thread.item_, diameter, side, FitRule::NOMINAL, &thread);
    return row && std::abs(row->major_ - thread.major_) <= 1.e-9;
}

}
