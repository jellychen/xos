/**
 * @file branch-text.cc
 * @brief Match common lines under a fixed dynamic programming budget per side.
 */

#include "branch-text.h"

#include "history.h"
#include "pages.h"

#include <algorithm>
#include <array>
#include <span>
#include <unordered_map>

namespace XOS::Strata::Detail {

namespace {

using Lines   = std::span<const View>;
using Index   = std::uint32_t;
using Matches = std::span<Index>;

constexpr Index       kNone  = UINT32_MAX;
constexpr std::size_t kCells = 1U << 20;

/**
 * @brief Reject embedded zeroes, malformed UTF-8 and non-scalar code points.
 * @param input Entire byte stream.
 * @return True when the content can participate in a text merge.
 */
bool Text(View input) noexcept {
    while (!input.empty()) {
        const auto lead = static_cast<unsigned char>(input.front());
        input.remove_prefix(1);
        if (lead < 128) {
            if (!lead) {
                return false;
            }
            continue;
        }
        const unsigned count = lead < 224 ? 1 : lead < 240 ? 2 : 3;
        if (lead < 194 || lead > 244 || input.size() < count) {
            return false;
        }
        const auto next = static_cast<unsigned char>(input.front());
        if ((lead == 224 && next < 160) || (lead == 237 && next >= 160) ||
            (lead == 240 && next < 144) || (lead == 244 && next >= 144)) {
            return false;
        }
        for (unsigned i = 0; i < count; ++i) {
            if ((input[i] & 0xc0) != 0x80) {
                return false;
            }
        }
        input.remove_prefix(count);
    }
    return true;
}

/**
 * @brief Keep CR bytes and the last empty line to preserve final-newline edits.
 * @param input Validated text.
 * @return Views into the original input.
 */
std::vector<View> SplitLines(View input) {
    std::vector<View> result;
    result.reserve(1 + std::count(input.begin(), input.end(), '\n'));
    for (;;) {
        const auto end = input.find('\n');
        result.push_back(input.substr(0, end));
        if (end == View::npos) {
            return result;
        }
        input.remove_prefix(end + 1);
    }
}

/**
 * @brief Match a bounded rectangle by longest common subsequence, preferring deletion on ties.
 * @param a Base lines.
 * @param b Edited lines.
 * @param out One absolute edited-line index per base line, initially absent.
 * @param offset Starting edited-line index of the rectangle.
 * @param table Reusable storage for suffix lengths.
 */
void Rectangle(Lines a, Lines b, Matches out, Index offset, std::vector<Index>& table) {
    const auto width = b.size() + 1;
    table.assign((a.size() + 1) * width, 0);
    for (auto i = a.size(); i-- > 0;) {
        auto* row = table.data() + i * width;
        for (auto j = b.size(); j-- > 0;) {
            row[j] = a[i] == b[j] ? row[width + j + 1] + 1 : std::max(row[width + j], row[j + 1]);
        }
    }
    Index i = 0, j = 0;
    while (i < a.size() && j < b.size()) {
        const auto cell = i * width + j;
        if (a[i] == b[j]) {
            out[i++] = offset + j++;
        } else if (table[cell + width] >= table[cell + 1]) {
            ++i;
        } else {
            ++j;
        }
    }
}

/**
 * @brief Find an increasing set of lines occurring exactly once in each range.
 * @param a Trimmed base sequence.
 * @param b Trimmed descendant sequence.
 * @return Ordered relative index pairs.
 */
std::vector<std::pair<Index, Index>> Anchors(Lines a, Lines b) {
    std::unordered_map<View, std::pair<Index, Index>> positions;
    for (Index i = 0; i < a.size(); ++i) {
        auto [entry, added] = positions.try_emplace(a[i], i, kNone);
        if (!added) {
            entry->second.first = kNone;
        }
    }
    for (Index j = 0; j < b.size(); ++j) {
        const auto found = positions.find(b[j]);
        if (found == positions.end()) {
            continue;
        }
        auto& [first, second] = found->second;
        if (second != kNone) {
            first = kNone;
        }
        second = j;
    }

    std::vector<std::pair<Index, Index>> tails;
    std::vector<Index>                   predecessor(a.size(), kNone);
    for (Index i = 0; i < a.size(); ++i) {
        const auto [first, second] = positions.find(a[i])->second;
        if (first != i || second == kNone) {
            continue;
        }
        const auto at = std::lower_bound(tails.begin(), tails.end(), std::pair{second, Index{0}});
        if (at != tails.begin()) {
            predecessor[i] = (at - 1)->second;
        }
        if (at == tails.end()) {
            tails.emplace_back(second, i);
        } else {
            *at = {second, i};
        }
    }
    if (!tails.empty()) {
        auto i = tails.back().second;
        for (auto at = tails.rbegin(); at != tails.rend(); ++at) {
            *at = positions.find(a[i])->second;
            i   = predecessor[i];
        }
    }
    return tails;
}

/**
 * @brief Share one table budget between all gaps in a large line comparison.
 * @param a Original lines.
 * @param b Edited lines.
 * @return Edited-line position of every retained original line.
 */
std::vector<Index> Align(Lines a, Lines b) {
    std::vector<Index> matches(a.size(), kNone), table;
    std::size_t        budget  = kCells;
    const auto         compare = [&](Index start, Index end, Index other, Index until, bool trim) {
        if (trim) {
            while (start < end && other < until && a[start] == b[other]) {
                matches[start++] = other++;
            }
            while (start < end && other < until && a[end - 1] == b[until - 1]) {
                matches[--end] = --until;
            }
        }
        if (start == end || other == until) {
            return true;
        }
        const std::uint64_t cells = (1ULL + end - start) * (1ULL + until - other);
        if (cells > budget) {
            return false;
        }
        budget -= cells;
        Rectangle(
            a.subspan(start, end - start),
            b.subspan(other, until - other),
            Matches(matches).subspan(start, end - start),
            other,
            table);
        return true;
    };
    Index end = static_cast<Index>(a.size()), until = static_cast<Index>(b.size());
    if (compare(0, end, 0, until, false)) {
        return matches;
    }
    Index i = 0, j = 0;
    while (i < end && j < until && a[i] == b[j]) {
        matches[i++] = j++;
    }
    while (i < end && j < until && a[end - 1] == b[until - 1]) {
        matches[--end] = --until;
    }
    if (!compare(i, end, j, until, false)) {
        const auto first = i, second = j;
        const auto fixed = Anchors(a.subspan(i, end - i), b.subspan(j, until - j));
        for (const auto& [x, y] : fixed) {
            compare(i, first + x, j, second + y, true);
            matches[first + x] = second + y;
            i                  = first + x + 1;
            j                  = second + y + 1;
        }
        compare(i, end, j, until, true);
    }
    return matches;
}

}

/**
 * @brief Read and classify all bytes before attempting a line merge.
 * @param engine Locked reader.
 * @param path Absolute path.
 * @param info Revision to inspect.
 * @param out Complete bounded text.
 * @return True for a verified ordinary UTF-8 file up to one MiB.
 */
bool ReadMergeText(Engine& engine, const std::string& path, const Version& info, std::string& out) {
    out.clear();
    if (!info.mode_ || IsDirectory(info) || !info.key_.empty() || info.size_ < 0 ||
        info.size_ > (1 << 20)) {
        return false;
    }
    out.reserve(static_cast<std::size_t>(info.size_));
    const auto page = engine.options_.page_size_;
    for (Number start = 0; start < info.size_; start += page) {
        const auto bytes = Load(engine, path, info.version_, start / page, {});
        const auto n     = static_cast<std::size_t>(std::min(page, info.size_ - start));
        if (engine.db_.error_ || bytes.size() < n) {
            return false;
        }
        out.append(reinterpret_cast<const char*>(bytes.data()), n);
    }
    return Text(out);
}

/**
 * @brief Use lines retained by both sides as boundaries for three-way decisions.
 * @param base Common ancestor.
 * @param left Destination.
 * @param right Source.
 * @param merged Output for a clean merge only.
 * @return False on the first conflicting interval.
 */
bool MergeLines(View base, View left, View right, std::string& merged) {
    merged.clear();
    const auto  original = SplitLines(base), ours = SplitLines(left), theirs = SplitLines(right);
    const auto  local = Align(original, ours), remote = Align(original, theirs);
    std::size_t line = 0, a = 0, b = 0;
    bool        first = true;
    const auto  emit  = [&](View value) {
        if (!first) {
            merged.push_back('\n');
        }
        first = false;
        merged.append(value);
    };
    for (std::size_t i = 0; i <= original.size(); ++i) {
        const bool last = i == original.size();
        if (!last && (local[i] == kNone || remote[i] == kNone)) {
            continue;
        }
        const auto x        = last ? ours.size() : local[i];
        const auto y        = last ? theirs.size() : remote[i];
        const auto previous = Lines(original).subspan(line, i - line);
        const auto l        = Lines(ours).subspan(a, x - a);
        const auto r        = Lines(theirs).subspan(b, y - b);
        const bool useRight = std::ranges::equal(l, previous);
        if (!useRight && !std::ranges::equal(r, previous) && !std::ranges::equal(l, r)) {
            return false;
        }
        for (const auto value : useRight ? r : l) {
            emit(value);
        }
        if (!last) {
            emit(original[i]);
            line = i + 1;
            a    = x + 1;
            b    = y + 1;
        }
    }
    return true;
}

}
