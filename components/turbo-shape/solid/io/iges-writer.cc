/**
 * @file iges-writer.cc
 * @brief Writes fixed-column IGES 5.3 records for standalone exact rational splines.
 * @details C++20 adaptation of SolidCore geometry. See solid/NOTICE.
 */

#include "text.h"

#include <chrono>
#include <cstdio>

namespace XOS::TS::Solid {

namespace Detail {
namespace {
/**
 * @brief Writes one right-aligned sequence number or directory field.
 * @param out Destination section.
 * @param value Nonnegative field value.
 * @param width Allocated column count.
 */
void Field(Text& out, std::size_t value, std::size_t width = 8) {
    char       digits[32];
    const auto end = std::to_chars(digits, digits + sizeof(digits), value).ptr;
    const auto n   = std::size_t(end - digits);
    out.Add(std::string_view("        ").substr(0, width - n));
    out.Add({digits, end});
}

/**
 * @brief Finishes a record with its section name and line number.
 * @param out Destination section.
 * @param letter Single section identifier.
 * @param number One-based sequence number.
 */
void End(Text& out, char letter, std::size_t number) {
    out.Add({&letter, 1});
    Field(out, number, 7);
    out.Add("\n");
}

/**
 * @brief Packs a logical record into 80-column physical lines.
 * @param out Destination section.
 * @param data Complete record to wrap.
 * @param section S, G or P.
 * @param lines Total section lines already emitted, updated on return.
 * @param entry For parameter records, their owning directory line.
 */
void Lines(
    Text&            out,
    std::string_view data,
    char             section,
    std::size_t&     lines,
    std::size_t      entry = 0) {
    constexpr std::string_view spaces =
        "                                                                        ";
    const std::size_t width = entry ? 64 : 72;
    while (!data.empty() && out.Valid()) {
        auto count = std::min(width, data.size());
        if (data.size() > width) {
            const auto comma = data.substr(0, width).rfind(',');
            if (comma != data.npos) {
                count = comma + 1;
            }
        }
        out.Add(data.substr(0, count));
        out.Add(spaces.substr(0, width - count));
        if (entry) {
            Field(out, entry);
        }
        End(out, section, ++lines);
        data.remove_prefix(count);
    }
}

/**
 * @brief Writes the two directory lines for an independent, untransformed spline.
 * @param out Directory section.
 * @param type Entity code.
 * @param entry First directory line.
 * @param start First parameter line.
 * @param count Number of parameter lines.
 */
void Directory(Text& out, unsigned type, std::size_t entry, std::size_t start, std::size_t count) {
    Field(out, type);
    Field(out, start);
    for (int i = 0; i < 6; ++i) {
        Field(out, 0);
    }
    out.Add("00000000");
    End(out, 'D', entry);
    Field(out, type);
    Field(out, 0);
    Field(out, 0);
    Field(out, count);
    Field(out, 0);
    out.Add("                        ");
    Field(out, 0);
    End(out, 'D', entry + 1);
}

/**
 * @brief Serializes the native knot directions, weights and Cartesian control net.
 * @param text Destination parameter stream.
 * @param u Curve or first surface direction.
 * @param v Optional second direction.
 * @param polygon U-fastest homogeneous controls.
 * @param closed Closed directions, U first.
 * @return True for a finite, positively weighted and supported object.
 */
bool Parameters(
    Text&                       text,
    const Basis&                u,
    const Basis*                v,
    std::span<const glm::dvec4> polygon,
    std::array<bool, 2>         closed) {
    if (polygon.empty()) {
        return false;
    }
    text.Add(v ? "128," : "126,");
    text.Index(u.Count() - 1);
    text.Add(",");
    if (v) {
        text.Index(v->Count() - 1);
        text.Add(",");
    }
    text.Index(u.Degree());
    text.Add(",");
    if (v) {
        text.Index(v->Degree());
        text.Add(",");
    } else {
        text.Add("0,");
    }
    text.Add(closed[0] ? "1," : "0,");
    if (v) {
        text.Add(closed[1] ? "1," : "0,");
    }
    const auto polynomial = std::ranges::all_of(polygon, [](const auto& h) { return h.w == 1.; });
    text.Add(polynomial ? "1," : "0,");
    text.Add(v ? "0,0" : "0");
    const auto value = [&](double n) {
        text.Add(",");
        text.Real(n);
    };
    for (auto k : u.Knots()) {
        value(k);
    }
    if (v) {
        for (auto k : v->Knots()) {
            value(k);
        }
    }
    for (const auto& point : polygon) {
        if (!(point.w > 0.)) {
            return false;
        }
        value(point.w);
    }
    for (const auto& point : polygon) {
        if (!text.Valid()) {
            return false;
        }
        for (int j = 0; j < 3; ++j) {
            value(point[j] / point.w);
        }
    }
    value(u.Range().x);
    value(u.Range().y);
    if (v) {
        value(v->Range().x);
        value(v->Range().y);
    } else {
        text.Add(",0.,0.,0.");
    }
    text.Add(";");
    return text.Valid();
}
}

/**
 * @brief Assembles sections in file order after determining all parameter pointers.
 * @param data Exact spline geometry expressed in millimetres.
 * @param output Destination retained on failure.
 * @return True only if directory and parameter streams fit the document budget.
 */
bool WriteIges(const Geometry& data, std::string& output) {
    if (data.curves_.size() + data.surfaces_.size() > kMaxRecords) {
        return false;
    }
    std::size_t start = 0, global = 0, entries = 0, params = 0;
    Text        file, parameterLines;
    Lines(file, "Turbo Shape exact spline geometry", 'S', start);
    const auto now = std::chrono::floor<std::chrono::seconds>(std::chrono::system_clock::now());
    const auto day = std::chrono::floor<std::chrono::days>(now);
    const std::chrono::year_month_day date(day);
    const std::chrono::hh_mm_ss       time(now - day);
    char                              stamp[16];
    if (std::snprintf(
            stamp,
            sizeof(stamp),
            "%04d%02u%02u.%02d%02d%02d",
            int(date.year()),
            unsigned(date.month()),
            unsigned(date.day()),
            int(time.hours().count()),
            int(time.minutes().count()),
            int(time.seconds().count())) != 15) {
        return false;
    }
    std::string header =
        "1H,,1H;,11HTurbo Shape,9Hshape.igs,11HTurbo Shape,11HTurbo Shape,32,38,6,308,15,"
        "11HTurbo Shape,1.,2,2HMM,1,1.,15H";
    header += stamp;
    header += ",1.E-9,1.E30,,,11,0,15H";
    header += stamp;
    header += ";";
    Lines(file, header, 'G', global);
    const auto write = [&](Text& fields, unsigned type) {
        std::string bytes;
        if (!fields.Finish(bytes)) {
            return false;
        }
        const auto first = params + 1;
        Lines(parameterLines, bytes, 'P', params, entries + 1);
        Directory(file, type, entries + 1, first, params + 1 - first);
        entries += 2;
        return parameterLines.Valid() && file.Valid();
    };
    for (const auto& c : data.curves_) {
        Text fields;
        if (!Parameters(fields, c.Space(), nullptr, c.Controls(), {c.IsClosed(), false}) ||
            !write(fields, 126)) {
            return false;
        }
    }
    for (const auto& s : data.surfaces_) {
        const auto* net    = std::get_if<Tensor>(s.Form());
        const auto  period = s.Domain().period_;
        Text        fields;
        if (!net ||
            !Parameters(
                fields,
                net->basis_[0],
                &net->basis_[1],
                net->controls_,
                {period.x > 0., period.y > 0.}) ||
            !write(fields, 128)) {
            return false;
        }
    }
    std::string bytes;
    if (!parameterLines.Finish(bytes)) {
        return false;
    }
    file.Add(bytes);
    file.Add("S");
    Field(file, start, 7);
    file.Add("G");
    Field(file, global, 7);
    file.Add("D");
    Field(file, entries, 7);
    file.Add("P");
    Field(file, params, 7);
    file.Add("                                        ");
    End(file, 'T', 1);
    return file.Finish(output);
}
}

}
