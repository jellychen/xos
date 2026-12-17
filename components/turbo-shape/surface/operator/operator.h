/**
 * @file operator.h
 * @brief Operator for halfedge mesh.
 */

#ifndef TS_SURFACE_OPERATOR_OPERATOR_H
#define TS_SURFACE_OPERATOR_OPERATOR_H

#include "chamfer/e/op.h"
#include "chamfer/e/isolate.h"
#include "chamfer/v/op.h"
#include "chamfer/round-shapes/include-all.h"
#include "deformation/op.h"
#include "deformation/op-contort-context.h"
#include "deformation/op-cubization-context.h"
#include "deformation/op-laplace-smoothing-context.h"
#include "deformation/op-sphericize-context.h"
#include "deformation/op-substantialize-context.h"
#include "deformation/op-taper-context.h"
#include "deformation/op-vertex-normal-offset-context.h"
#include "vertex/op.h"
#include "vertex/op-chamfer-context.h"
#include "vertex/op-expand-and-shrink-context.h"
#include "vertex/op-extrusion-face-context.h"
#include "edge/op.h"
#include "edge/op-cut-context.h"
#include "edge/op-extrusion-context.h"
#include "edge/op-ringcut-context.h"
#include "edge/op-drift-context.h"
#include "face/op.h"
#include "face/op-extrude-context.h"
#include "face/op-extract-context.h"
#include "face/op-haulout-context.h"
#include "face/op-merge-context.h"
#include "statistics/op.h"
#include "misc/op.h"
#include "uv/op.h"

#endif
