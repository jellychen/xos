/**
 * @file dxf-writer.cc
 * @brief Encodes planar and spatial spline curves as bounded ASCII DXF records.
 * @details C++20 adaptation of SolidCore geometry. See solid/NOTICE.
 */

#include "text.h"

#include <algorithm>

namespace XOS::TS::Solid {

namespace Detail {
/**
 * @brief Writes each curve as an exact ASCII DXF SPLINE, retaining projective weights.
 * @param data Input curves without surface records.
 * @param output Buffer replaced only after successful encoding.
 * @return False on geometry or size that would require a lossy conversion.
 */
bool WriteDxf(const Geometry& data, std::string& output) {
    Text out;
    if (!data.surfaces_.empty() || data.curves_.size() > Detail::kMaxRecords) {
        return false;
    }
    out.Add("0\nSECTION\n2\nHEADER\n9\n$ACADVER\n1\nAC1015\n0\nENDSEC\n0\nSECTION\n2\nENTITIES\n");
    std::size_t groups = 0;
    for (const auto& curve : data.curves_) {
        const auto knots   = curve.Space().Knots();
        const auto polygon = curve.Controls();
        if (polygon.empty() || knots.size() > 32767) {
            return false;
        }
        const bool weighted = std::ranges::any_of(polygon, [](const auto& h) { return h.w != 1.; });
        groups += knots.size() + polygon.size() * (weighted ? 4 : 3) + 8;
        if (groups > Detail::kMaxControls) {
            return false;
        }
        out.Add("0\nSPLINE\n100\nAcDbEntity\n8\n0\n100\nAcDbSpline\n70\n");
        out.Index((weighted ? 4u : 0u) + (curve.IsClosed() ? 1u : 0u));
        out.Add("\n71\n");
        out.Index(curve.Space().Degree());
        out.Add("\n72\n");
        out.Index(knots.size());
        out.Add("\n73\n");
        out.Index(polygon.size());
        out.Add("\n74\n0\n");
        for (double k : knots) {
            out.Add("40\n");
            out.Real(k);
            out.Add("\n");
        }
        if (weighted) {
            for (const auto& h : polygon) {
                if (!(h.w > 0.)) {
                    return false;
                }
                out.Add("41\n");
                out.Real(h.w);
                out.Add("\n");
            }
        }
        for (const auto& h : polygon) {
            for (int j = 0; j < 3; ++j) {
                out.Add(j == 0 ? "10\n" : j == 1 ? "20\n" : "30\n");
                out.Real(h[j] / h.w);
                out.Add("\n");
            }
        }
        if (!out.Valid()) {
            return false;
        }
    }
    out.Add("0\nENDSEC\n0\nEOF\n");
    return out.Finish(output);
}
}

}
