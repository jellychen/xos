/**
 * @file v.cc
 * @brief Review print risks separately from mesh validation.
 */

#include "v.h"
#include "../layout/v.h"
#include "../label/v.h"
#include "../button/v.h"
#include "../section/v.h"
#include "../property-cell/v.h"

namespace XOS::Sr3d::Detail {

/**
 * @brief Review print risks separately from mesh validation.
 * @param send Event sink copied into the declaration.
 * @return A detached declaration owned by the caller.
 */
Node PrintProperties(const Dispatch& send) {
    return Build::Column().Gap(kPanelGap).Children(
        Section(
            "@analyze",
            "scan",
            Build::Column().Children(
                PropertyCell("@material", Label("FDM · PLA")),
                PropertyCell("@size", Label("132 × 82 × 105 mm")),
                PropertyCell("@bed", Label("256 × 256 × 256 mm")))),
        Section(
            "@results",
            "chart-no-axes-column",
            Build::Column().Gap(4).Children(
                Label("@demo", kBodySize, kAccent),
                PropertyCell("@overhang", Label("45°")),
                PropertyCell("@wall", Label("0.8 mm")),
                Button("@report", Bind(send, Command::PLANS), "file-box", kField))));
}

}
