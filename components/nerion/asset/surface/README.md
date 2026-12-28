# CAD assets in Nerion

Desktop builds with the Turbo Shape source tree and the CAD feature enabled can use the ordinary model dispatcher.

```cpp
#include "components/nerion/asset/model/loader.h"
#include "components/nerion/asset/surface/surface-loader.h"

auto asset = XOS::Nerion::ModelLoader{}.Load("flange.step");
auto finer = XOS::Nerion::SurfaceLoader{}.Load("canopy.iges", 0.01);
```

Add the returned scene group to the host scene. The immutable `cad_` handle keeps the source definitions, exact geometry and assembly graph alive. Code inspecting those records should include Turbo Shape's `solid/io/geometry.h`. Repeated occurrences reference shared render geometry with independent placement matrices. Use `SurfaceLoader::Decode` to obtain only the exact source model when the caller owns tessellation and picking.

| Extension | Geometry |
| --- | --- |
| STEP, STP | Supported B-rep solids, assembly occurrences, circular sheets, independent spline patches and curves |
| IGES, IGS | Supported untransformed arcs, lines, rational B-spline curves and type 128 surfaces |
| OBJ | Untrimmed Bézier and B-spline tensor surfaces including rational weights, continuations and relative indices. Polygonal files retain the Wavefront loader. |
| DXF | Curve entities supported by the Turbo Shape DXF reader |

The CAD reader accepts up to 64 MiB. It preserves the kernel's coordinate conventions. STEP bodies use millimeters. Independent spline data follows source units. The rendering tolerance is positive and defaults to 0.02 model units. Trimmed OBJ patches and files mixing free-form and polygonal OBJ geometry are rejected. A failed load does not install a partial scene. The Sr3D editor consumes solid and sheet pieces only.

The desktop build shares a single exact kernel with Sr3D. Builds without the CAD kernel define `NXR_DISABLE_CAD`. The regression target `sr3d_cad_tests` checks public dispatch, assembly instancing, mixed curve and surface files, validation, editing and project replay.
