"""Render the NXR2 ray inputs in Blender Cycles. Pass input, output, list and SPP after --."""

import argparse
import json
import math
import sys
import time
import traceback
from pathlib import Path

import bpy
import numpy as np
from mathutils import Matrix, Vector


def values(stream):
    """Read one numeric metadata record, leaving binary payloads untouched."""
    return list(map(float, stream.readline().split()))


def image(data):
    """Create a raw linear texture. Input memory starts at UV origin, as in Tracer."""
    height, width = data.shape[:2]
    result = bpy.data.images.new("Linear", width, height, alpha=True, float_buffer=True)
    result.colorspace_settings.name = 'Non-Color'
    result.alpha_mode = 'CHANNEL_PACKED'
    result.pixels.foreach_set(np.asarray(data, dtype=np.float32).ravel())
    result.update()
    return result


def read_texture(stream):
    """Decode source texels before interpolation and retain their UV mapping."""
    w, h, half, srgb, channel, u, v, linear, *transform = values(stream)
    dtype = '<f2' if half else 'u1'
    data = np.fromfile(stream, dtype, int(w*h*4)).reshape(int(h), int(w), 4).astype('f')
    if not half:
        data /= 255
        if srgb:
            rgb = data[:, :, :3]
            rgb[:] = np.where(rgb <= 0.04045, rgb/12.92, ((rgb+0.055)/1.055)**2.4)
    return image(data), int(channel), int(u), int(v), linear, np.array(transform).reshape(2, 3)


def set_camera(scene, frame):
    """Reconstruct an off-axis perspective or orthographic camera without changing axes."""
    left, right, bottom, top, near, far, ortho = frame[12:]
    camera = bpy.data.cameras.new('Camera')
    obj = bpy.data.objects.new('View', camera)
    scene.collection.objects.link(obj)
    scene.camera = obj
    axes = Matrix([frame[6:9], frame[9:12], -Vector(frame[3:6])])
    obj.matrix_world = Matrix.Translation(Vector(frame[:3])) @ axes.transposed().to_4x4()
    camera.sensor_fit = 'HORIZONTAL'
    camera.clip_start = near
    camera.clip_end = far if math.isfinite(far) else 1e9
    if ortho:
        camera.type = 'ORTHO'
        camera.ortho_scale = right-left
    else:
        camera.lens = camera.sensor_width*near/(right-left)
    camera.shift_x = (right+left)/(2*(right-left))
    camera.shift_y = (top+bottom)/(2*(right-left))
    scene.render.pixel_aspect_y = 1
    scene.render.pixel_aspect_x = 1
    aspect = (right-left)/(top-bottom)*scene.render.resolution_y/scene.render.resolution_x
    if aspect > 1:
        scene.render.pixel_aspect_x = aspect
    else:
        scene.render.pixel_aspect_y = 1/aspect


def set_world(scene, stream, background):
    """Separate primary visibility from indirect illumination for constant backgrounds."""
    scene.world = bpy.data.worlds.new('World')
    scene.world.use_nodes = True
    tree = scene.world.node_tree
    new, link = tree.nodes.new, tree.links.new
    mix = new('ShaderNodeMixRGB')
    link(new('ShaderNodeLightPath').outputs['Is Camera Ray'], mix.inputs[0])
    for index, enabled in enumerate(background[4:6], 1):
        if enabled:
            rgba = np.ones((512, 1024, 4), 'f')
            rgba[:, :, :3] = np.fromfile(stream, '<f4', 512*1024*3).reshape(512, 1024, 3)
            texture = new('ShaderNodeTexEnvironment')
            texture.image = image(rgba)
            link(texture.outputs[0], mix.inputs[index])
        else:
            rgb = np.array(background[:3])*background[3] if index == 2 else np.zeros(3)
            mix.inputs[index].default_value = (*rgb, 1)
    link(mix.outputs[0], tree.nodes['Background'].inputs[0])


def add_light(scene, record, flags):
    """Match directional irradiance and point intensity in linear units."""
    position = Vector(record[:3])
    color = np.array(record[3:6])
    radius, inner, outer, decay = record[9:]
    kind = 'SUN' if radius < 0 else 'SPOT' if outer > 0 else 'POINT'
    light = bpy.data.lights.new(kind, kind)
    obj = bpy.data.objects.new(kind, light)
    scene.collection.objects.link(obj)
    intensity = max(color.max(), 1e-12)
    light.color = color/intensity
    if kind == 'SUN':
        light.energy = intensity
        light.angle = 0
        obj.rotation_euler = (-position).to_track_quat('-Z', 'Y').to_euler()
    else:
        obj.location = position
        light.energy = 4*math.pi*intensity
        light.shadow_soft_size = 0
        if decay in (0, 1):
            light.use_nodes = True
            tree = light.node_tree
            falloff = tree.nodes.new('ShaderNodeLightFalloff')
            falloff.inputs['Strength'].default_value = 1
            tree.links.new(falloff.outputs['Constant' if decay == 0 else 'Linear'],
                           tree.nodes['Emission'].inputs['Strength'])
        if radius > 0 or decay not in (0, 1, 2):
            flags.add("light-falloff")
        if kind == 'SPOT':
            obj.rotation_euler = Vector(record[6:9]).to_track_quat('-Z', 'Y').to_euler()
            light.spot_size = 2*math.acos(outer)
            light.spot_blend = 1-math.acos(inner)/math.acos(outer) if outer < inner <= 1 else 0
            flags.add("spot")


def shader(row, textures, ambient):
    """Build native Cycles closures, with Tracer's explicit ambient term as local emission."""
    kind, rough, metal, ior, transmission, er, eg, eb, tex, side, opacity = row[3:14]
    mat = bpy.data.materials.new('Surface')
    mat.use_nodes = True
    tree = mat.node_tree
    new, link = tree.nodes.new, tree.links.new
    tree.nodes.clear()
    color = new('ShaderNodeVertexColor')
    color.layer_name = 'Tint'
    base = color.outputs[0]
    if tex:
        source, _, wrap, _, linear, _ = textures[int(tex)]
        node = new('ShaderNodeTexImage')
        node.image = source
        node.interpolation = 'Linear' if linear else 'Closest'
        node.extension = ('EXTEND', 'REPEAT', 'MIRROR')[wrap]
        product = new('ShaderNodeVectorMath')
        product.operation = 'MULTIPLY'
        link(base, product.inputs[0])
        link(node.outputs[0], product.inputs[1])
        base = product.outputs[0]
    if kind == 0:
        surface = new('ShaderNodeEmission')
    elif kind == 1:
        surface = new('ShaderNodeBsdfDiffuse')
    elif kind == 3 and np.min(row[17:]) >= 1:
        # A unit Phong F0 leaves no diffuse BSDF. Keep authored tint for ambient only.
        surface = new('ShaderNodeBsdfAnisotropic')
        surface.distribution = 'GGX'
        surface.inputs['Roughness'].default_value = rough
    else:
        if kind == 3:
            # Map the neutral normal-incidence reflectance to a dielectric IOR.
            root = math.sqrt(np.clip(row[17:].mean(), 0, 0.9999))
            ior = (1+root)/(1-root)
        surface = new('ShaderNodeBsdfPrincipled')
        surface.inputs['Metallic'].default_value = metal
        surface.inputs['Roughness'].default_value = rough
        surface.inputs['IOR'].default_value = ior
        surface.inputs['Transmission Weight'].default_value = transmission
    if kind == 3 and np.min(row[17:]) >= 1:
        surface.inputs[0].default_value = (1, 1, 1, 1)
    else:
        link(base, surface.inputs[0])
    result = surface.outputs[0]
    geo = new('ShaderNodeNewGeometry')
    if kind and (any(ambient) or er or eg or eb):
        irradiance = new('ShaderNodeVectorMath')
        irradiance.operation = 'MAXIMUM'
        irradiance.inputs[0].default_value = ambient[:3]
        if ambient[3]:
            normal = new('ShaderNodeSeparateXYZ')
            link(geo.outputs['Normal'], normal.inputs[0])
            term = None
            for i in range(3):
                scale = new('ShaderNodeVectorMath')
                scale.operation = 'SCALE'
                scale.inputs[0].default_value = ambient[4+i*3:7+i*3]
                link(normal.outputs[i], scale.inputs['Scale'])
                add = new('ShaderNodeVectorMath')
                add.operation = 'ADD'
                if term is None:
                    add.inputs[0].default_value = ambient[:3]
                else:
                    link(term, add.inputs[0])
                link(scale.outputs[0], add.inputs[1])
                term = add.outputs[0]
            link(term, irradiance.inputs[0])
        scale = new('ShaderNodeVectorMath')
        scale.operation = 'SCALE'
        link(irradiance.outputs[0], scale.inputs[0])
        scale.inputs['Scale'].default_value = (1-metal)*(1-transmission)/math.pi
        radiance = new('ShaderNodeVectorMath')
        radiance.operation = 'MULTIPLY_ADD'
        link(base, radiance.inputs[0])
        link(scale.outputs[0], radiance.inputs[1])
        radiance.inputs[2].default_value = er, eg, eb
        emission = new('ShaderNodeEmission')
        link(radiance.outputs[0], emission.inputs[0])
        add = new('ShaderNodeAddShader')
        link(result, add.inputs[0])
        link(emission.outputs[0], add.inputs[1])
        result = add.outputs[0]
    if opacity < 1 or (side != 2 and not transmission):
        factor = new('ShaderNodeMath')
        factor.operation = 'MULTIPLY'
        factor.inputs[0].default_value = opacity
        factor.inputs[1].default_value = 1
        if side != 2 and not transmission:
            front = geo.outputs['Backfacing']
            if side == 0:
                invert = new('ShaderNodeMath')
                invert.operation = 'SUBTRACT'
                invert.inputs[0].default_value = 1
                link(front, invert.inputs[1])
                front = invert.outputs[0]
            link(front, factor.inputs[1])
        mix = new('ShaderNodeMixShader')
        link(factor.outputs[0], mix.inputs[0])
        link(new('ShaderNodeBsdfTransparent').outputs[0], mix.inputs[1])
        link(result, mix.inputs[2])
        result = mix.outputs[0]
    link(result, new('ShaderNodeOutputMaterial').inputs[0])
    return mat


def add_mesh(scene, stream, materials, textures, counts, ambient, flags):
    """Populate one indexed mesh with corner tint, source normals and transformed UVs."""
    _, triangles, vertices = counts
    vertex = np.fromfile(stream, '<f4', vertices*19).reshape(-1, 19)
    face = np.fromfile(stream, '<u4', triangles*7).reshape(-1, 7)
    xyz = np.fromfile(stream, '<f4', triangles*12).reshape(-1, 3, 4)[:, :, :3]
    if stream.read(1):
        raise ValueError("Unconsumed input")
    if not triangles:
        flags.add('no-triangles')
        return
    indices, draw = face[:, :3].copy(), face[:, 3]
    winding = np.cross(xyz[:, 1]-xyz[:, 0], xyz[:, 2]-xyz[:, 0])
    flip = (winding*face[:, 4:].view('<f4')).sum(axis=1) < 0
    positions = np.zeros((vertices, 3), 'f')
    positions[indices.ravel()] = xyz.reshape(-1, 3)
    indices[flip] = indices[flip, ::-1]
    mesh = bpy.data.meshes.new('Mesh')
    obj = bpy.data.objects.new('Geometry', mesh)
    scene.collection.objects.link(obj)
    mesh.vertices.add(vertices)
    mesh.vertices.foreach_set('co', positions.ravel())
    mesh.loops.add(triangles*3)
    mesh.loops.foreach_set('vertex_index', indices.astype('i').ravel())
    mesh.polygons.add(triangles)
    mesh.polygons.foreach_set('loop_start', np.arange(triangles, dtype='i')*3)
    mesh.update(calc_edges=True)
    mesh.polygons.foreach_set('use_smooth', materials[draw, 14] == 0)
    normals = vertex[:, :3].copy()
    normals /= np.maximum(np.linalg.norm(normals, axis=1)[:, None], 1e-20)
    mesh.normals_split_custom_set_from_vertices(normals)
    colors = vertex[indices.ravel(), 7:11].copy()
    colors.reshape(-1, 3, 4)[:, :, :3] *= materials[draw, None, :3]
    tint = mesh.color_attributes.new(name='Tint', type='FLOAT_COLOR', domain='CORNER')
    tint.data.foreach_set('color', colors.ravel())
    if len(textures) > 1:
        uvs = np.zeros((triangles, 3, 2), 'f')
        for index, (_, channel, u, v, _, matrix) in enumerate(textures[1:], 1):
            mask = materials[draw, 11] == index
            start = 11+2*channel
            coords = vertex[indices[mask], start:start+2]
            uvs[mask] = coords @ matrix[:, :2].T + matrix[:, 2]
            if u != v:
                flags.add('mixed-wrap')
        mesh.uv_layers.new().data.foreach_set('uv', uvs.ravel())
    slots = {}
    slots_by_draw = np.zeros(len(materials), dtype='i')
    for i in np.unique(draw):
        row = materials[i]
        key = tuple(row[3:14]) + tuple(row[17:])
        if key not in slots:
            slots[key] = len(slots)
            mesh.materials.append(shader(row, textures, ambient))
        slots_by_draw[i] = slots[key]
    mesh.polygons.foreach_set('material_index', slots_by_draw[draw])
    mesh.update()


def select_device(scene, device):
    """Require a real GPU for a GPU trial. Never measure a silent CPU substitution."""
    if device == 'CPU':
        scene.cycles.device = 'CPU'
        return ['CPU']
    prefs = bpy.context.preferences.addons['cycles'].preferences
    prefs.compute_device_type = device
    if device == 'METAL':
        prefs.metalrt = 'ON'
    devices = prefs.get_devices_for_type(device)
    for gpu in devices:
        gpu.use = gpu.type == device
    names = [gpu.name for gpu in devices if gpu.use]
    if not names or not prefs.has_active_device():
        raise RuntimeError('No enabled ' + device + ' Cycles device')
    scene.cycles.device = 'GPU'
    return names


def render(source, output, samples, device='CPU', runs=0):
    """Write full precision scene-linear pixels, with no view transform or denoising."""
    bpy.ops.wm.read_factory_settings(use_empty=True)
    scene = bpy.context.scene
    scene.render.engine = 'CYCLES'
    devices = select_device(scene, device)
    scene.cycles.samples = samples
    scene.cycles.max_bounces = 4
    scene.cycles.diffuse_bounces = 4
    scene.cycles.glossy_bounces = 4
    scene.cycles.transparent_max_bounces = 32
    scene.cycles.use_denoising = False
    scene.cycles.use_adaptive_sampling = False
    scene.cycles.pixel_filter_type = 'BOX'
    scene.cycles.sample_clamp_indirect = 0
    scene.cycles.blur_glossy = 0
    scene.render.resolution_percentage = 100
    scene.render.image_settings.file_format = 'OPEN_EXR'
    scene.render.image_settings.color_depth = '32'
    scene.render.image_settings.color_mode = 'RGBA'
    scene.render.filepath = str(output.with_suffix('.exr'))
    flags = set()
    with source.open('rb') as stream:
        version, *header = stream.readline().split()
        if version == b'NXR2D':
            scene.cycles.max_bounces = 0
        elif version != b'NXR2':
            raise ValueError('Unknown ray input')
        w, h, nodes, volumes, views, probe = map(int, header)
        scene.render.resolution_x, scene.render.resolution_y = w, h
        set_camera(scene, values(stream))
        background = values(stream)
        ambient = values(stream)
        punctual, area = map(int, values(stream))
        for name, count in [('volume', volumes), ('array-camera', views), ('probe', probe),
                            ('clip', background[6]), ('ibl', any(background[4:6])),
                            ('area', area), ('sh2', ambient[3] > 1)]:
            if count:
                flags.add(name)
        for _ in range(punctual):
            add_light(scene, values(stream), flags)
        counts = tuple(map(int, values(stream)))
        materials = np.array([values(stream) for _ in range(counts[0])], 'f').reshape(-1, 20)
        for name, mask in [('omitted', materials[:, 15]), ('extended', materials[:, 16]),
                           ('alpha', materials[:, 13] < 1), ('phong', materials[:, 3] == 3),
                           ('pbr', materials[:, 3] == 2)]:
            if mask.any():
                flags.add(name)
        textures = [None] + [read_texture(stream) for _ in range(int(stream.readline()))]
        set_world(scene, stream, background)
        add_mesh(scene, stream, materials, textures, counts, ambient, flags)
    # Match one Tracer submission, including scene sync but excluding EXR writes.
    # Keep the first iteration as a separate warm-up. The normal export below is untimed.
    scene.render.use_persistent_data = False
    times = []
    if runs:
        for run in range(runs+1):
            start = time.perf_counter_ns()
            status = bpy.ops.render.render(write_still=False)
            duration = (time.perf_counter_ns()-start)/1e6
            if 'FINISHED' not in status:
                raise RuntimeError(f'Cycles failed on trial {run}')
            times.append(duration)
            print('TIME', source.stem, run, duration, device, *devices, flush=True)
    if 'FINISHED' not in bpy.ops.render.render(write_still=True):
        raise RuntimeError('No reference image')
    frame = bpy.data.images.load(scene.render.filepath, check_existing=False)
    pixels = np.empty(w*h*4, 'f')
    frame.pixels.foreach_get(pixels)
    if not np.isfinite(pixels).all():
        raise ValueError('Nonfinite Cycles pixel')
    pixels.reshape(h, w, 4)[::-1].tofile(output.with_suffix('.rgba32f'))
    stats = dict(width=w, height=h, nodes=nodes, draws=counts[0], triangles=counts[1],
                 skipped=int(materials[:, 15].sum()), textures=len(textures)-1,
                 lights=punctual, flags=sorted(flags), bounces=scene.cycles.max_bounces, spp=samples, blender=bpy.app.version_string)
    stats.update(device=device, devices=devices, warmup_ms=times[:1], render_ms=times[1:])
    output.with_suffix('.json').write_text(json.dumps(stats))


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    for key in ('src', 'dst', 'ids', 'spp'):
        parser.add_argument(key)
    parser.add_argument('--device', default='CPU', choices=['CPU', 'METAL', 'CUDA', 'OPTIX', 'HIP', 'ONEAPI'])
    parser.add_argument('--runs', default=0, type=int)
    args = parser.parse_args(sys.argv[sys.argv.index('--')+1:])
    if not 0 <= args.runs <= 100 or not 1 <= int(args.spp) <= 4096:
        parser.error('Expected 0–100 timed runs and 1–4096 samples')
    src, dst, ids, spp = args.src, args.dst, args.ids, args.spp
    Path(dst).mkdir(exist_ok=True, parents=True)
    failures = []
    for name in Path(ids).read_text().splitlines():
        try:
            if not name.replace('_', '').isalnum():
                raise ValueError('Invalid id')
            render(Path(src)/(name+'.rays'), Path(dst).resolve()/name, int(spp), args.device, args.runs)
            print('OK', name, flush=True)
        except Exception:
            failures.append(name)
            traceback.print_exc()
            print('FAIL', name, flush=True)
    if failures:
        raise RuntimeError(str(failures))
