"""Generate a matched solid viewport fixture with Blender's own Workbench renderer.

Run blender --background --factory-startup --python inspect-reference.py -- DIRECTORY.
The native test reads the two triangulated OBJs, never the reference pixels as input.
"""

from pathlib import Path
import math
import sys

import bmesh
import bpy
from mathutils import Vector


def export_triangles(obj, path, *, smooth_normals):
    """Freeze the same triangle diagonals for the OBJ loader and the Workbench pass."""
    data = obj.data
    mesh = bmesh.new()
    mesh.from_mesh(data)
    bmesh.ops.triangulate(mesh, faces=list(mesh.faces))
    mesh.to_mesh(data)
    mesh.free()
    data.update()
    with path.open("w", encoding="ascii") as stream:
        for vertex in data.vertices:
            x, y, z = obj.matrix_world @ vertex.co
            stream.write(f"v {x:.9g} {y:.9g} {z:.9g}\n")
        for vertex in data.vertices if smooth_normals else data.polygons:
            x, y, z = vertex.normal
            stream.write(f"vn {x:.9g} {y:.9g} {z:.9g}\n")
        for face in data.polygons:
            corners = (f"{i + 1}//{i + 1 if smooth_normals else face.index + 1}"
                       for i in face.vertices)
            stream.write("f " + " ".join(corners) + "\n")


def main(output):
    """Use a neutral, unoccluded solid view to isolate shading from editor overlays."""
    output.mkdir(parents=True, exist_ok=True)
    scene = bpy.context.scene
    scene.render.engine = "BLENDER_WORKBENCH"
    scene.display.render_aa = "OFF"
    scene.render.resolution_x = 768
    scene.render.resolution_y = 880
    scene.render.resolution_percentage = 100
    scene.render.film_transparent = True
    scene.render.image_settings.file_format = "PNG"
    scene.render.image_settings.color_mode = "RGBA"
    scene.render.image_settings.color_depth = "8"
    scene.render.dither_intensity = 0
    scene.view_settings.view_transform = "Standard"
    shading = scene.display.shading
    shading.light = "STUDIO"
    shading.studio_light = "Default"
    shading.use_world_space_lighting = False
    shading.color_type = "MATERIAL"
    shading.show_specular_highlight = True
    shading.show_object_outline = False
    shading.show_cavity = False
    shading.show_shadows = False

    # Use the stock cube and Suzanne. Exporting explicit normals lets the same input test
    # both GPU face derivatives and interpolated vertex normals.
    cube = bpy.data.objects["Cube"]
    material = cube.data.materials[0]
    bpy.ops.mesh.primitive_monkey_add(location=(0, 0, 2.16))
    head = bpy.context.object
    head.data.materials.append(material)
    bpy.context.view_layer.update()
    export_triangles(head, output / "suzanne.obj", smooth_normals=True)
    export_triangles(cube, output / "cube.obj", smooth_normals=False)

    camera = scene.camera
    camera.location = (8.5, -4.15, 5.15)
    camera.rotation_euler = (Vector((0, 0, 0.45)) - camera.location).to_track_quat("-Z", "Y").to_euler()
    camera.data.sensor_fit = "VERTICAL"
    camera.data.lens = camera.data.sensor_height / (2 * math.tan(math.radians(17.5)))
    camera.data.ortho_scale = 6.6
    for name, projection, smooth in [
        ("perspective", "PERSP", False),
        ("orthographic", "ORTHO", False),
        ("smooth", "PERSP", True),
        ("metallic", "PERSP", True),
        ("diffuse", "PERSP", False),
    ]:
        camera.data.type = projection
        if name == "metallic":
            material.diffuse_color = (0.72, 0.30, 0.08, 1)
            material.metallic = 0.85
            material.roughness = 0.18
        elif name == "diffuse":
            shading.show_specular_highlight = False
        for face in head.data.polygons:
            face.use_smooth = smooth
        head.data.update()
        scene.render.filepath = str(output / (name + ".png"))
        bpy.ops.render.render(write_still=True)


if __name__ == "__main__":
    main(Path(sys.argv[sys.argv.index("--") + 1]).resolve())
