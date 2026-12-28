/**
 * @file solid-thread-compare.cc
 * @brief Replays the ordered thread catalogue and independent helical cutter queries.
 */
#if defined(__clang__)
#pragma clang fp contract(off)
#endif

#include <solid/threads/class-limits.h>
#include <solid/threads/drill.h>
#include <solid/threads/fit.h>

#include <charconv>
#include <cmath>
#include <iomanip>
#include <iostream>
#include <limits>
#include <sstream>
#include <stdexcept>

namespace {
using namespace XOS::TS::Solid::Threads;

/**
 * @brief Prints a list without reordering or deduplicating aliases.
 * @param names Names in catalogue order.
 */
void Names(const auto& names) {
    bool first = true;
    for (const auto& name : names) {
        if (!first) {
            std::cout << '|';
        }
        std::cout << name;
        first = false;
    }
    std::cout << '\n';
}

/**
 * @brief Replays every listed size in millimetres.
 */
void SeriesRows() {
    for (const auto& info : Items()) {
        if (ItemInfo(info.item_) != &info) {
            throw std::runtime_error("unstable series index");
        }
        const auto item = info.item_;
        char       buffer[64];
        const auto end = std::to_chars(
            buffer,
            buffer + sizeof buffer,
            LargestMajor(item).value_or(-1.),
            std::chars_format::fixed);
        std::cout << static_cast<unsigned>(item) << '\t' << info.name_ << '\t'
                  << std::string_view(buffer, end.ptr - buffer) << '\t' << Designations(item).size()
                  << '\t' << info.group_name_ << '\n';
        const double k = info.inch_ ? 25.4 : 1.;
        for (const auto& row : Designations(item)) {
            const double d = row.major_ * k, p = row.pitch_ * k;
            std::cout << row.name_ << '\t' << SizeOf(item, d, p).value_or("-") << '\t'
                      << WriteSize(item, d, p).value_or("-") << '\t'
                      << Spell(row.name_, "demo", true).value_or("-") << '\t';
            Names(SizesAt(item, d));
        }
        for (auto side : {Side::EXTERNAL, Side::INTERNAL}) {
            std::cout << "on\t";
            Names(DesignationsOn(item, side));
        }
    }
}

/**
 * @brief Evaluates a basic or tolerance-shifted cutter at the requested depth.
 * @param line Designation, side, depth fraction and optional six diameter bounds.
 */
void Trial(const std::string& line) {
    const auto pos  = line.find('\t');
    auto       spec = Find(line.substr(0, pos));
    if (!spec) {
        std::cout << "-\n";
        return;
    }
    std::istringstream input(line.substr(pos + 1));
    bool               inside = false;
    double             level  = 0.;
    if (!(input >> inside >> level)) {
        throw std::runtime_error("invalid cutter query");
    }
    const auto side = inside ? Side::INTERNAL : Side::EXTERNAL;
    Limits     limits{side};
    const auto useLimits = !(input >> std::ws).eof();
    if (useLimits) {
        for (auto* pair : {&limits.major_, &limits.pitch_, &limits.minor_}) {
            for (auto& field : *pair) {
                double value = 0.;
                if (!(input >> value)) {
                    throw std::runtime_error("missing diameter bound");
                }
                if (value != -1.) {
                    field = value;
                }
            }
        }
    }
    auto span = Span(*spec, side);
    std::cout << span.x << ' ' << span.y;
    const auto* bounds = useLimits ? &limits : nullptr;
    if (auto groove = ModelledGroove(*spec, side, bounds)) {
        const auto&  g            = *groove;
        const double radius       = g.crest_ + (g.root_ - g.crest_) * level;
        const auto   e            = g.Extents(radius);
        const auto   shifted      = g.AtMajor(2. * g.crest_ + g.pitch_);
        const auto [points, wide] = g.Section(g.crest_);
        for (double value :
             {g.flanks_.x,
              g.flanks_.y,
              g.crest_,
              g.flat_,
              g.root_,
              g.depth_,
              g.pitch_,
              g.taper_.value_or(-1.),
              g.gauge_.value_or(-1.),
              g.length_.value_or(-1.),
              g.Width(radius),
              e.x,
              e.y,
              g.MajorRadius(),
              shifted.crest_,
              shifted.root_,
              g.StartMajor(),
              g.Reach(),
              ModelledCrestDiameter(*spec, side, bounds).value(),
              wide}) {
            std::cout << ' ' << value;
        }
        for (auto p : points) {
            std::cout << ' ' << p.x << ' ' << p.y;
        }
    }
    std::cout << '\n';
}

/**
 * @brief Prints the drill recommendation and ordered stock rows.
 * @param name Thread designation.
 */
void Drills(const std::string& name) {
    auto t    = Find(name).value();
    auto best = DefaultDrill(t);
    if (!best) {
        std::cout << "-\n";
        return;
    }
    auto range = TapDrillRange(t).value();
    std::cout << DefaultTapDrill(t).value() << ' '
              << (best->source_ <= DrillSource::HANDBOOK ? int(best->source_) : -1) << ' '
              << range.x << ' ' << range.y;
    for (const auto& row : TapDrills(t)) {
        std::cout << ' ' << row.diameter_ << ' ' << int(row.source_);
        if (row.source_ <= DrillSource::HANDBOOK) {
            std::cout << ' ' << int(row.class_) << ' ' << row.percent_.value_or(-1) << ' '
                      << row.oversize_.value_or(-1.) << ' ' << row.hole_.value_or(-1.) << ' '
                      << row.hole_mm_.value_or(-1.) << ' ' << row.hole_percent_.value_or(-1) << ' '
                      << row.marked_;
        }
    }
    std::cout << '\n';
}

/**
 * @brief Prints class order, native limits, published limits and downstream geometry.
 * @param line Designation with optional side and class label.
 */
void Classes(const std::string& line) {
    const auto pos  = line.find('\t');
    auto       spec = Find(line.substr(0, pos));
    if (!spec) {
        std::cout << "unknown\n";
        return;
    }
    if (pos == std::string::npos) {
        bool first = true;
        for (auto grade : Grades(*spec)) {
            if (!first) {
                std::cout << '|';
            }
            std::cout << int(grade.side_) << ':' << grade.name_;
            first = false;
        }
        std::cout << '\n';
        return;
    }
    if (line.size() < pos + 3) {
        throw std::runtime_error("missing grade side");
    }
    const Grade grade{
        std::string_view(line).substr(pos + 3),
        line[pos + 1] == '0' ? Side::EXTERNAL : Side::INTERNAL};
    if (auto bounds = LimitsFor(*spec, grade)) {
        for (auto set : {bounds->native_, bounds->Published()}) {
            for (auto pair : {set.major_, set.pitch_, set.minor_}) {
                for (auto x : pair) {
                    std::cout << x.value_or(-1.) << ' ';
                }
            }
        }
    }
    const auto range = TapDrillRange(*spec, grade).value_or(glm::dvec2(-1.));
    std::cout << range.x << ' ' << range.y << ' '
              << ModelledCrestDiameter(*spec, grade).value_or(-1.);
    if (auto g = ModelledGroove(*spec, grade)) {
        std::cout << ' ' << g->crest_ << ' ' << g->flat_ << ' ' << g->root_ << ' ' << g->depth_;
    }
    std::cout << '\n';
}

/**
 * @brief Replays a written size or a diameter and pitch query.
 * @param line Label or tab-separated series and millimetre pair.
 */
void ReadSize(const std::string& line) {
    auto name = line;
    if (line.find('\t') != line.npos) {
        std::istringstream args(line);
        unsigned           item     = 0;
        double             diameter = 0., pitch = 0.;
        if (!(args >> item >> diameter >> pitch)) {
            throw std::runtime_error("invalid size");
        }
        auto written = WriteSize(Item(item), diameter, pitch);
        if (!written) {
            std::cout << "-\n";
            return;
        }
        name = std::move(*written);
    }
    std::cout << name << '\t';
    auto t = Find(name);
    if (!t) {
        std::cout << "-\n";
        return;
    }
    std::cout << t->name_ << '\t' << int(t->item_) << '\t' << t->listed_ << '\t' << t->left_hand_
              << '\t' << int(t->starts_) << '\t' << (t->class_.empty() ? "-" : t->class_) << '\t'
              << t->major_ << '\t' << t->pitch_ << '\t';
    Classes(name);
}

/**
 * @brief Checks handedness, selecting an invalid class and orientation independently.
 */
void Check() {
    const Grade bore{"6H", Side::INTERNAL};
    const auto  screw     = Find("M8xPh2.5P1.25-6H-LH").value();
    const auto  published = LimitsFor(screw, bore).value().Published();
    if (screw.starts_ != 2 || !screw.left_hand_ || screw.class_ != "6H" ||
        published.minor_ != Bounds{6.647, 6.912} ||
        TapDrillRange(screw, bore) != glm::dvec2(6.647, 6.912) ||
        LimitsFor(screw, {"6H", Side::EXTERNAL}) || Find("M8-6H6H") || Find("M8xPh3P2")) {
        throw std::runtime_error("metric class or lead mismatch");
    }
    const auto inch = Find("1/4-20 UNC-2A").value();
    const auto made = LimitsFor(inch, {inch.class_, Side::EXTERNAL}).value();
    if (!made.inch_ || made.native_.major_ != Bounds{.2408, .2489} ||
        made.Published().major_ != Bounds{6.1163, 6.3221} ||
        made.Millimetres().major_[0] != .2408 * 25.4) {
        throw std::runtime_error("inch rounding mismatch");
    }
    const auto  taper = Find("Rc 1/2").value();
    const Grade gauge{"internal", Side::INTERNAL};
    if (LimitsFor(taper, gauge) || ModelledGroove(taper, gauge) || !TapDrillRange(taper, gauge)) {
        throw std::runtime_error("taper should be gauged");
    }
    auto   m = Find("M8-LH").value();
    Limits bad{};
    bad.major_ = {9., 8.};
    if (!m.left_hand_ || Find("M0") ||
        CustomDesignation(Custom::V, 1., std::numeric_limits<double>::infinity()) ||
        ModelledGroove(m, Side::INTERNAL, &bad) || ModelledGroove(m, Side::EXTERNAL, &bad)) {
        throw std::runtime_error("invalid specification or class accepted");
    }
    for (auto side : {Side::EXTERNAL, Side::INTERNAL}) {
        auto g               = BasicGroove(m, side).value();
        auto [points, width] = g.Section(g.crest_);
        double area          = 0.;
        for (unsigned i = 0; i < 4; ++i) {
            auto p = points[i], q = points[(i + 1) % 4];
            area += p.x * q.y - p.y * q.x;
        }
        if (!(area > 0. && width > 0.)) {
            throw std::runtime_error("invalid M8 cut section");
        }
    }
}
}

/**
 * @brief Runs local invariants and the selected replay mode.
 * @param argc Argument count.
 * @param argv Optional catalogue or custom mode.
 * @return Zero on success.
 */
int main(int argc, char** argv) {
    std::ios::sync_with_stdio(false);
    std::cin.tie(nullptr);
    std::cout << std::setprecision(17);
    Check();
    const std::string_view mode = argc > 1 ? argv[1] : "";
    if (mode == "--fits") {
        unsigned item = 0, side = 0, rule = 0;
        double   diameter = 0.;
        while (std::cin >> item >> side >> rule >> diameter) {
            std::string name;
            std::getline(std::cin >> std::ws, name);
            auto chosen = Fit(Item(item), diameter, Side(side), FitRule(rule));
            std::cout << chosen.value_or("-") << '\t';
            if (name == "-") {
                std::cout << '-';
            } else {
                std::cout << Fits(Find(name).value(), Side(side), diameter);
            }
            std::cout << '\n';
        }
    } else if (mode == "--series") {
        SeriesRows();
    } else if (mode == "--custom") {
        unsigned profile = 0;
        double   d = 0., p = 0., angle = 0., level = 0.;
        while (std::cin >> profile >> d >> p >> angle >> level) {
            std::cout << CustomDesignation(static_cast<Custom>(profile), d, p, angle).value_or("-")
                      << '\n';
        }
    } else {
        std::string line;
        while (std::getline(std::cin, line)) {
            if (mode == "--read") {
                ReadSize(line);
            } else if (mode == "--grade-queries") {
                std::cout << line << '\t';
                Classes(line);
            } else if (mode == "--grades") {
                Classes(line);
            } else if (mode == "--drills") {
                Drills(line);
            } else {
                Trial(line);
            }
        }
    }
    return 0;
}
