/**
 * @file event.cc
 * @brief Sorts close contacts by the actual generating geometry.
 * @details C++20 adaptation of SolidCore planar hatching. See solid/NOTICE.
 */

#if defined(__clang__)
#pragma clang fp contract(off)
#endif

#include "event.h"

namespace XOS::TS::Solid::Detail::Hatch {

namespace {
/**
 * @brief Shared message when no strict contact order can be proved.
 */
constexpr std::string_view kUnordered = "unresolved boundary contact ordering";

/**
 * @brief Determines which side of an upward crossing contains a site.
 * @param site Contact to locate.
 * @param edge Upward crossing edge.
 * @return Sign relative to the edge.
 * @throws Refusal On an ambiguous straddling interval.
 */
int Side(const Event& site, const Event& edge) {
    Require(site.kind_ != Event::Kind::CIRCLE, kUnordered);
    const auto first = Orient(edge.low_, edge.high_, site.low_);
    if (site.kind_ == Event::Kind::VERTEX) {
        return first;
    }
    const auto last = Orient(edge.low_, edge.high_, site.high_);
    Require(!first || !last || first == last, kUnordered);
    return last ? last : first;
}

/**
 * @brief Compares a pair in stable insertion order.
 * @param a Contact being inserted.
 * @param b Earlier contact.
 * @return True when a comes strictly before b.
 * @throws Refusal If the contacts cannot be ordered.
 */
bool Before(const Event& a, const Event& b) {
    if (a.kind_ == b.kind_ && a.key_ == b.key_) {
        return false;
    }
    if (a.at_.hi_ < b.at_.lo_) {
        return true;
    }
    if (b.at_.hi_ < a.at_.lo_) {
        return false;
    }
    const int side = b.kind_ == Event::Kind::EDGE   ? Side(a, b)
                     : a.kind_ == Event::Kind::EDGE ? -Side(b, a)
                                                    : 0;
    Require(side != 0, kUnordered);
    return side > 0;
}
}

/**
 * @brief Orders contacts and emits open material spans, excluding coincident edges.
 * @param events Member contacts reused as scratch space.
 * @param windows Cleared before the sweep.
 * @param budget Shared allowance including comparisons.
 * @throws Refusal On unresolved ordering or inconsistent parity.
 */
void Sweep(std::vector<Event>& events, std::vector<Window>& windows, Budget& budget) {
    windows.clear();
    for (std::size_t i = 1; i < events.size(); ++i) {
        const Event item = events[i];
        std::size_t j    = i;
        while (j > 0) {
            budget.Work();
            if (!Before(item, events[j - 1])) {
                break;
            }
            events[j] = events[j - 1];
            --j;
        }
        events[j] = item;
    }

    bool inside   = false;
    int  boundary = 0;
    for (std::size_t i = 0; i < events.size();) {
        const auto& first = events[i];
        budget.Work();
        if (inside && boundary == 0) {
            const auto start = events[i - 1].at_, end = first.at_;
            Require(start.hi_ < end.lo_, kUnordered);
            windows.push_back({
                {start, start.Middle()},
                {  end,   end.Middle()}
            });
        }
        inside ^= first.toggle_;
        boundary += first.boundary_;
        ++i;
        while (i < events.size() && events[i].key_ == first.key_ &&
               events[i].kind_ == first.kind_) {
            budget.Work();
            const auto& next = events[i++];
            Require(next.at_ == first.at_);
            inside ^= next.toggle_;
            boundary += next.boundary_;
        }
        Require(boundary >= 0, "inconsistent boundary intervals");
    }
    Require(!inside && boundary == 0, "inconsistent boundary crossings");
}

}
