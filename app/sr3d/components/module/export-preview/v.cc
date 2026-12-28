/**
 * @file v.cc
 * @brief Show the exported asset separately from the editable scene.
 */

#include "v.h"
#include "../property-cell/v.h"
#include "../label/v.h"
#include "../layout/v.h"
#include "components/ui/view/controller/basic/image.h"

namespace XOS::Sr3d::Detail {

/**
 * @brief Show the exported asset separately from the editable scene.
 * @param image True for the image export preview.
 * @return A detached declaration owned by the caller.
 */
Node ExportPreview(bool image) {
    return Build::Column().Width(300).Background(Tone("#1e1e20", "#e7ebf0")).Radius(11).Padding(15).Gap(10).Children(
        Build::View("ImageView").Height(186).OnCreate<UI::ImageView>([image](UI::ImageView& view) {
            view.SetImage(LoadLayer(image ? "render-preview" : "mesh-preview"));
        }),
        Label(image ? "@sampleImage" : "@sampleMesh", kDialogTitleSize),
        Divider(),
        PropertyCell(image ? "@format" : "@triangles", Label(image ? "PNG" : "29,628")),
        Label(image ? "@offlineImage" : "132 mm", kBodySize, kMuted));
}

}
