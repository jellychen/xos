/**
 * @file command.h
 * @brief Declare presentation events without retaining sibling views.
 */

#ifndef APP_SR3D_EVENT_COMMAND_H
#define APP_SR3D_EVENT_COMMAND_H

#include <functional>

namespace XOS::Sr3d::Detail {

/**
 * @brief Typed intents shared by native controls and their owning controllers.
 * @details The action bus transports integers. Keep the toolbar routes and their insertion
 *          actions stable across modules. Append new actions at the end of the enum.
 */
enum class Command {
    /**
     * @brief Select dismiss.
     */
    DISMISS,
    SCENE_FOLDER,
    SCENE_REVEAL,
    SCENE_REMOVE,
    /** @brief Run a topology operation. */
    MESH_ACTION,
    /** @brief Arm or dismiss an interactive mesh tool. */
    MESH_HANDLE,
    /** @brief Adjust the pending bevel profile and re-evaluate its original cage. */
    MESH_SEGMENTS,
    /** @brief Commit an edge profile after the width gesture ends. */
    MESH_ACCEPT,
    /** @brief Preview a subdivision level. */
    MESH_LEVEL,
    /** @brief Set the local operation axis. */
    MESH_AXIS,
    /** @brief Choose the mirror source. */
    MESH_SIDE,
    /** @brief Adjust the edit distance. */
    MESH_DISTANCE,
    /** @brief Adjust seam tolerance. */
    MESH_TOLERANCE,
    /** @brief Clear component selection. */
    MESH_CLEAR,
    /** @brief Toggle control polygons. */
    MESH_CAGE,
    MESH_XRAY,
    /** @brief Show only the active object while editing. */
    MESH_ISOLATE,

    /**
     * @brief Pick local or world axes on a single object.
     */
    TRANSFORM_SPACE,
    /**
     * @brief Freeze the generated geometry as an editable mesh.
     */
    CONVERT_MESH,
    /**
     * @brief Reset all generator parameters as a single edit.
     */
    RESET_PRIMITIVE,
    /**
     * @brief Step a subdivision count by its signed one-based field index.
     */
    STEP_PARAMETER,
    /**
     * @brief Open the free camera controls without rebuilding the workspace.
     */
    ORBIT,
    /**
     * @brief Snap to a signed world axis, preserving projection and zoom.
     */
    VIEW_AXIS,
    /**
     * @brief Select an explicit signed view without toggling the opposite direction.
     */
    VIEW_DIRECTION,
    /**
     * @brief Frame the current selection, or all visible geometry for a nonzero argument.
     */
    VIEW_FRAME,
    /**
     * @brief Request undo or redo of the latest camera gesture.
     */
    VIEW_HISTORY,
    /**
     * @brief Continue a history request when the camera did not consume it.
     */
    DOCUMENT_HISTORY,
    /**
     * @brief Select mode menu.
     */
    MODE_MENU,
    /**
     * @brief Select mode.
     */
    MODE,
    /**
     * @brief Select language menu.
     */
    LANGUAGE_MENU,
    /**
     * @brief Select language.
     */
    LANGUAGE,
    /**
     * @brief Open the global appearance selector.
     */
    THEME_MENU,
    /**
     * @brief Select the application appearance without editing the active scene.
     */
    THEME,
    /**
     * @brief Select app menu.
     */
    APP_MENU,
    /**
     * @brief Select document menu.
     */
    DOCUMENT_MENU,
    /**
     * @brief Select add menu.
     */
    ADD_MENU = 35,
    /**
     * @brief Choose a mesh from the local filesystem.
     */
    PROJECT_OPEN = 36,
    PROJECT_SAVE,
    PROJECT_SAVE_AS,
    PROJECT_RECOVER,
    AUDIT_REPAIR,
    AUDIT_APPLY,
    AUDIT_CANCEL,
    AUDIT_COMPARE,
    AUDIT_CAP,
    EXPORT_SCOPE,
    /**
     * @brief Choose the file category before opening a system file dialog.
     */
    IMPORT_MENU = 46,
    IMPORT_MODEL = 47,
    IMPORT_IMAGE = 48,
    REFERENCE_OPACITY,
    WORLD_TOGGLE,
    WORLD_GRAVITY_PRESET,
    WORLD_GRAVITY_X,
    WORLD_GRAVITY_Y,
    WORLD_GRAVITY_Z,
    WORLD_QUALITY,
    WORLD_GROUND,
    WORLD_FRICTION,
    WORLD_BOUNCE,
    WORLD_RESET,
    PHYSICS_PREVIEW,
    PHYSICS_DROP,
    PHYSICS_RESTORE,
    PHYSICS_BAKE,
    PHYSICS_PIN,
    PHYSICS_RESET,
    PHYSICS_SURFACE,
    PHYSICS_ENABLED,
    PHYSICS_BODY,
    PHYSICS_SHAPE,
    PHYSICS_MASS,
    PHYSICS_FRICTION,
    PHYSICS_BOUNCE,
    PHYSICS_DRAG,
    PHYSICS_SPIN,

    /**
     * @brief Select add.
     */
    ADD = 75,
    /**
     * @brief Select select.
     */
    SELECT,
    /**
     * @brief Select the visible document element hit by a dashboard ray.
     */
    PICK_OBJECT,
    /**
     * @brief Clear the scene selection without toggling an empty selection on.
     */
    DESELECT_ALL,
    /** @brief Remove selected unlocked roots in the object workspace as one undo step. */
    DELETE_SELECTED,
    /**
     * @brief Select align.
     */
    ALIGN,
    /**
     * @brief Select tools.
     */
    TOOLS,
    /**
     * @brief Select tool.
     */
    TOOL,
    /**
     * @brief Select vertex.
     */
    VERTEX,
    /**
     * @brief Select edge.
     */
    EDGE,
    /**
     * @brief Select face.
     */
    FACE,
    /**
     * @brief Select operator.
     */
    OPERATOR,
    /**
     * @brief Select brush.
     */
    BRUSH,
    SCULPT_CHANNEL,
    SCULPT_LEVEL,
    MASK_MODE,
    PAINT_COLOR,
    PAINT_RED,
    PAINT_GREEN,
    PAINT_BLUE,
    PAINT_GROUP,
    BRUSH_DENSITY,
    STABILIZER,
    PRESSURE_STRENGTH,
    PRESSURE_RADIUS,
    BRUSH_RADIUS,
    BRUSH_STRENGTH,
    BRUSH_SPACING,
    BRUSH_FALLOFF,
    /** @brief Subdivide long edges under brush strokes. */
    SURFACE_ONLY,
    LOCK_BOUNDARY,
    ADAPTIVE,
    /** @brief Invert the sculpt direction or erase mask weights. */
    INVERT_BRUSH,
    /**
     * @brief Select radius.
     */
    RADIUS,
    /**
     * @brief Select strength.
     */
    STRENGTH,
    /**
     * @brief Select spacing.
     */
    SPACING,
    /**
     * @brief Select falloff.
     */
    FALLOFF,
    /**
     * @brief Select symmetry.
     */
    SYMMETRY,
    /**
     * @brief Select mask.
     */
    MASK,
    /**
     * @brief Select voxel.
     */
    VOXEL,
    VOXEL_SOLID,
    /**
     * @brief Select remesh.
     */
    REMESH,
    /**
     * @brief Select material.
     */
    MATERIAL,
    /**
     * @brief Select environment.
     */
    ENVIRONMENT,
    /**
     * @brief Select trace.
     */
    TRACE,
    /**
     * @brief Select part.
     */
    PART,
    /**
     * @brief Select preset.
     */
    PRESET,
    FINISH_KIND,
    FINISH_MENU,
    FINISH_HOVER,
    FINISH_PREVIEW,
    FINISH_VALUE,
    FINISH_PICKER,
    FINISH_COLOR,
    FINISH_MAP_MENU,
    FINISH_MAP,
    FINISH_LOAD,
    FINISH_RESET,
    FINISH_COPY,
    FINISH_PASTE,
    FINISH_SAMPLE,
    FINISH_BROWSE,
    FINISH_COMPARE,
    FINISH_SPLIT,
    /**
     * @brief Select power.
     */
    POWER,
    /**
     * @brief Select roughness.
     */
    ROUGHNESS,
    /**
     * @brief Select metal.
     */
    METAL,
    /**
     * @brief Select samples.
     */
    SAMPLES,
    /**
     * @brief Select bounces.
     */
    BOUNCES,
    /**
     * @brief Select denoise.
     */
    DENOISE,
    /**
     * @brief Select resolution.
     */
    RESOLUTION,
    /**
     * @brief Select render.
     */
    RENDER,
    /**
     * @brief Edit the viewport quality of the current document without switching backends.
     */
    RASTER_MSAA,
    RASTER_SHADOWS,
    HIGH_SHADOW_SIZE,
    HIGH_INDIRECT,
    HIGH_CONTACT,
    HIGH_REFLECTIONS,
    TRACE_VIEWPORT,
    TRACE_PREVIEW_SAMPLES,
    /**
     * @brief Select tree.
     */
    TREE,
    /**
     * @brief Select filter.
     */
    FILTER,
    /**
     * @brief Select search.
     */
    SEARCH,
    /**
     * @brief Select visibility.
     */
    VISIBILITY,
    /**
     * @brief Select locked.
     */
    LOCKED,
    /**
     * @brief Select project.
     */
    PROJECT,
    /**
     * @brief Select diagnose.
     */
    DIAGNOSE,
    /**
     * @brief Select inspect.
     */
    INSPECT,
    /**
     * @brief Complete one inspection job on the UI sequence.
     */
    FINISH_PASS,
    /**
     * @brief Skip the remaining simulated work and show the example report.
     */
    SKIP_SCAN,
    /**
     * @brief Select advanced.
     */
    ADVANCED,
    /**
     * @brief Select compare.
     */
    COMPARE,
    /**
     * @brief Select back.
     */
    BACK,
    /**
     * @brief Select apply.
     */
    APPLY,
    /**
     * @brief Revert the last sample repair and restore inspection.
     */
    UNDO_REPAIR,
    /**
     * @brief Switch the paired cameras between the model and its example patch.
     */
    COMPARE_DETAIL,
    /**
     * @brief Select print.
     */
    PRINT,
    /**
     * @brief Select outline.
     */
    OUTLINE,
    /**
     * @brief Select patch.
     */
    PATCH,
    /**
     * @brief Select detail.
     */
    DETAIL,
    /**
     * @brief Select original.
     */
    ORIGINAL,
    /**
     * @brief Select lock.
     */
    LOCK,
    /**
     * @brief Select reset.
     */
    RESET,
    /**
     * @brief Select length.
     */
    LENGTH,
    /**
     * @brief Select smooth.
     */
    SMOOTH,
    /**
     * @brief Select passes.
     */
    PASSES,
    /**
     * @brief Select previous.
     */
    PREVIOUS,
    /**
     * @brief Select next.
     */
    NEXT,
    /**
     * @brief Select projection.
     */
    PROJECTION,
    /**
     * @brief Select activate.
     */
    ACTIVATE,
    /**
     * @brief Select about.
     */
    ABOUT,
    /** @brief Open the owner-modal system font picker. */
    FONT_PICKER,
    ADD_TEXT = 187,
    TEXT_EDIT,
    TEXT_PROFILE,
    TEXT_PICK,
    TEXT_FACE,
    /** @brief Clear the local font search. */
    FONT_CLEAR,
    /** @brief Stable SystemFonts::List index confirmed by this window. */
    FONT_SELECTED,
    /**
     * @brief Select printer.
     */
    PRINTER,
    /**
     * @brief Select send.
     */
    SEND,
    /**
     * @brief Select export.
     */
    EXPORT,
    /**
     * @brief Select image.
     */
    IMAGE,
    /**
     * @brief Select plans.
     */
    PLANS,
    /**
     * @brief Select close.
     */
    CLOSE,
    /**
     * @brief Select minimize.
     */
    MINIMIZE,
    /**
     * @brief Select zoom.
     */
    ZOOM,
    /**
     * @brief Select confirm.
     */
    CONFIRM,
    /**
     * @brief Select example.
     */
    EXAMPLE,
    /**
     * @brief Select format.
     */
    FORMAT,
    /**
     * @brief Select remove.
     */
    REMOVE,
    /**
     * @brief Select cancel.
     */
    CANCEL,
    /** @brief Select the sculpt workspace material capture. */
    SCULPT_MATCAP,
    /** @brief Temporarily shade the viewport without modifying history. */
    MATCAP_PREVIEW,
    /** @brief Switch between the mask and the last used sculpt brush. */
    TOGGLE_MASK,
    /** @brief Choose a painted or projected mask. */
    MASK_SHAPE,
    /** @brief Select visible surface only, or project through the mesh. */
    MASK_THROUGH,
    /** @brief Select visible unlocked document roots. */
    OBJECT_ALL,
    /** @brief Invert the selection within the current view. */
    OBJECT_INVERT,
    /** @brief Toggle temporary isolation without changing saved flags. */
    OBJECT_SOLO,
    /** @brief Hide the selection in a single history step. */
    OBJECT_HIDE,
    /** @brief Show hidden objects and leave any temporary isolation. */
    OBJECT_REVEAL,
    /** @brief Choose how to place the selection on the print bed. */
    PLACEMENT_MENU = 217,
    /** @brief Change output coordinates without altering the open scene. */
    EXPORT_POSITION,
    /** @brief Manage light nodes separately from editable mesh indices. */
    LIGHT_MENU = 219,
    ADD_LIGHT = 220,
    PICK_LIGHT,
    SHOW_LIGHT,
    REMOVE_LIGHT,
    LIGHT_COLOR,
    COLOR_MENU,
    COLOR_PREVIEW,
    LIGHT_ENERGY,
    LIGHT_HEADING,
    LIGHT_ELEVATION,
    /**
     * @brief Adjust the orbit radius of a positional emitter in millimetres.
     */
    LIGHT_DISTANCE,
    /**
     * @brief Restore default parameters without changing the target or light type.
     */
    LIGHT_RESET,
    /**
     * @brief Toggle helper overlays independently for each workspace.
     */
    LIGHT_GUIDES,
    LIGHT_CONE,
    LIGHT_WIDTH,
    LIGHT_HEIGHT,
    /** @brief Control the PBR preview and the two independent indirect contributions. */
    SCENE_LIGHTING,
    /**
     * @brief Choose a local HDR or sRGB panorama from the desktop.
     */
    IBL_LOAD,
    /**
     * @brief Choose an image from the bundled environment strip.
     */
    IBL_PRESET,
    /**
     * @brief Rotate an environment about the world vertical.
     */
    IBL_ROTATION,
    /**
     * @brief Remove the local panorama and restore its default controls.
     */
    IBL_CLEAR,
    AMBIENT_TOGGLE,
    IBL_ENERGY,
    AMBIENT_COLOR,
    /** @brief Restore one brush without resetting the rest of the palette. */
    RESET_BRUSH,
    /** @brief Return to the sculpt tool that owns a protected layer from the inspection. */
    REVIEW_SCULPT_LAYER,
    /** @brief Change trace cost without altering the current material or OIDN setting. */
    TRACE_PRESET,
    /**
     * @brief Open the camera inspector without changing the current rendering tier.
     */
    CAMERA,
    /**
     * @brief Restore the original automatic lens without moving the camera.
     */
    LENS_RESET,
    /**
     * @brief Choose a standard focal length in millimeters.
     */
    LENS_PRESET,
    /** @brief Clear a transform channel or the complete pose on selected objects. */
    TRANSFORM_RESET,
    /** @brief Reveal voxel settings for an incomplete inspection without running a rebuild. */
    REVIEW_VOXEL,
    /**
     * @brief Inspect an actual finding in a report row, or leave with a negative row.
     */
    AUDIT_FOCUS,
    /**
     * @brief Move one entry inside the current set of marked issues.
     */
    AUDIT_STEP,
    /**
     * @brief Toggle proportional numeric resizing in this tab.
     */
    TRANSFORM_LINK,
    /**
     * @brief Open the single-object repair workspace, reusing a valid report if available.
     */
    REPAIR_OPEN,
    /**
     * @brief Return to the same object without accepting a proposed change.
     */
    REPAIR_EXIT,
    /**
     * @brief Preview all repairs including open boundaries on the isolated candidate only.
     */
    REPAIR_PREVIEW,
    /**
     * @brief Choose a duplicate output for a candidate without mutating its source.
     */
    REPAIR_KEEP_SOURCE,
    /**
     * @brief Select a non-destructive repair scope in this tab.
     */
    REPAIR_SCOPE,
    /**
     * @brief Set the maximum opening diameter in hundredths of a millimeter.
     */
    REPAIR_LIMIT,
    /** @brief Set flat (0) or automatic (1) shading for the object selection. */
    SHADE_MODE,
    /** @brief Commit the dihedral limit once at the end of a gesture. */
    SHADE_ANGLE,
    /** @brief Isolated rig editor intents. */
    RIG_OPEN, RIG_ACTION, RIG_SELECT, RIG_FIELD, RIG_FRAME, RIG_CLIP, RIG_CONTROL, RIG_MOVE_KEY,
    SURFACE_NEW, SURFACE_FILTER, SURFACE_TOGGLE, SURFACE_COLLAPSE, SURFACE_DRAW, SURFACE_CREATE,
    SURFACE_INPUT, SURFACE_MATCH, SURFACE_SNAP, SURFACE_GRID, SURFACE_PAGE, SURFACE_PIECE, SURFACE_PLUS, SURFACE_SWAP,
    SURFACE_BEGIN, SURFACE_MORE, SURFACE_KEEP, SURFACE_EXTENT, SURFACE_ROWS, SURFACE_PITCH,
    SURFACE_BRIDGE_A, SURFACE_BRIDGE_B, SURFACE_TENSION_A, SURFACE_TENSION_B,
    SURFACE_SENSE, SURFACE_CONTINUITY, SURFACE_TRIM, SURFACE_COMB, SURFACE_REPICK,
    SURFACE_UNPOINT, SURFACE_SPLINE_MODE, SURFACE_SIDES, SURFACE_VERTICAL, SURFACE_CIRCUMSCRIBE, SURFACE_NORMAL, SURFACE_PLANE, SURFACE_PLANE_OFFSET, SURFACE_CENTER, SURFACE_MODE, SURFACE_U, SURFACE_V, SURFACE_WIDTH,
    SURFACE_HEIGHT, SURFACE_ANGLE, SURFACE_REDRAW, SURFACE_SECOND, SURFACE_SETBACK, SURFACE_CHAIN, SURFACE_WIRE, SURFACE_FIND, SURFACE_QUERY, SURFACE_NEXT, SURFACE_EXPORT, SURFACE_TOOL, SURFACE_AXIS, SURFACE_AMOUNT,
    SURFACE_TYPE, SURFACE_DRAG, SURFACE_END, SURFACE_ACCEPT, SURFACE_CANCEL, SURFACE_CLEAR,
    SURFACE_KNIFE, SURFACE_STROKE_FIELD, SURFACE_STROKE_INPUT, SURFACE_STROKE_AXIS, SURFACE_W,
    SURFACE_CHOOSE, SURFACE_CONVERT, SURFACE_ALL, SURFACE_CURVE_DRAW, SURFACE_RECTANGLE,
    SURFACE_PLANAR, SURFACE_VISIBILITY, SURFACE_SNAP_KIND, SURFACE_GRID_STEP,
    SURFACE_MATCAP, SURFACE_FOLD, SURFACE_LENS_RESET,
    SURFACE_INVERT, SURFACE_ADJACENT, SURFACE_HIDE, SURFACE_ISOLATE, SURFACE_SHOW_PIECE,
    SURFACE_XRAY, SURFACE_OVERLAYS, SURFACE_SIDEBAR, SURFACE_REPEAT,
    SURFACE_CUT_ROLE, SURFACE_CUT_KIND, SURFACE_CUT_EXTEND, SURFACE_CUT_SCREEN, SURFACE_CUT_REMOVE,
    SURFACE_REBUILD_MODE, SURFACE_REBUILD_TOLERANCE, SURFACE_REBUILD_CORNERS,
    SURFACE_REBUILD_COUNT, SURFACE_REBUILD_DEGREE, SURFACE_REBUILD_SPANS, SURFACE_REBUILD_WEIGHT,
    SURFACE_ARC_FLIP, SURFACE_EXTRUDE_PICK, SURFACE_DRAFT_DRAG, SURFACE_WALL, SURFACE_WALL_DRAG, SURFACE_INDIVIDUAL, SURFACE_BOOL_ROLE, SURFACE_BOOL_MODE, SURFACE_BOOL_GRAB, SURFACE_BOOL_MOTION,
    BRUSH_LIBRARY,
    /**
     * @brief Select quad (0) or voxel (1) reconstruction.
     */
    REMESH_METHOD,
    /**
     * @brief Set the optional positive face limit or zero for automatic sizing.
     */
    REMESH_LIMIT,
    /**
     * @brief Toggle hard feature constraints.
     */
    REMESH_SHARP,
    /**
     * @brief Set the feature angle in degrees.
     */
    REMESH_ANGLE,
    /**
     * @brief Set the voxel size by its preset index.
     */
    REMESH_SIZE,
    /**
     * @brief Toggle filling enclosed cavities.
     */
    REMESH_FILL,
    /**
     * @brief Restore the defaults for the active method.
     */
    REMESH_RESET,
    /**
     * @brief Start an object reconstruction, optionally retrying with automatic sizing.
     */
    REMESH_PREVIEW,
    /**
     * @brief Select the original, split, or reconstructed surface.
     */
    REMESH_VIEW,
    /**
     * @brief Update the split position in thousandths. Negative values are transient.
     */
    REMESH_SPLIT,
    /**
     * @brief Toggle the polygon boundary overlays.
     */
    REMESH_WIRE,
    /** @brief Convert the selected exact solid to an editable mesh in one history step. */
    SOLID_TO_MESH,
    /** @brief Discard the pending conversion without modifying the scene. */
    CANCEL_SOLID_MESH,
    /** @brief Confirm the current polyline or remove its last control point. */
    KNIFE_COMMIT,
    KNIFE_BACK,
    KNIFE_SHAPE,
    KNIFE_SIDES,
    EDIT_MORE_MENU,
};
/**
 * @brief Copy this sink into an actionable node. The integer carries a choice or delta.
 */
using Dispatch = std::function<void(Command, int)>;
/**
 * @brief A single activation on the UI thread.
 */
using Click = std::function<void()>;

}

#endif
