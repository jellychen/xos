"""Record native Blender IK positions for the C++ rig tests.

Run from the repository root with Blender's bundled Python.

    blender -b --factory-startup --python-exit-code 1 -P benchmark/turbo-shape/rig-blender.py \
        -- /tmp/turbo-shape-rig-blender.txt /tmp/turbo-shape-rig-skin.txt

The optional second file captures two skinning policies on the same 108 vertices.
Each whitespace-delimited IK row has 34 numeric columns, with no header.
Read id, kind, upper length, lower length, lower FK Z angle in radians, then five
XYZ triples for target, pole, elbow, tip and child tail. Kinds are 0 for reachable,
1 for beyond maximum reach, -1 for inside minimum reach and 2 for a singular FK
start. Clamp the unreachable requests when comparing positions. The child is one
unit long, outside the two-bone constraint and connected to the tip. Two blocks follow, one per driven bone, with the
world quaternion (WXYZ) and an off-axis marker (XYZ) at the tail.

The identity armature uses +Y for rest bones and zero roll. With a positive initial
local Z bend and pole_angle=0, Blender bends the elbow toward the projected pole.
The zero-angle controls expose cases where Blender remains straight. Every output
position comes from the evaluated armature, including failed or incomplete solves.
"""

import math
from pathlib import Path
import sys

import bpy
from mathutils import Vector


def build_arm(upper, lower):
    """Create a three-bone arm and independent target and pole controls."""
    scene = bpy.context.scene
    data = bpy.data.armatures.new("IK")
    arm = bpy.data.objects.new("Rig", data)
    target = bpy.data.objects.new("Target", None)
    pole = bpy.data.objects.new("Pole", None)
    for obj in (arm, target, pole):
        scene.collection.objects.link(obj)

    bpy.context.view_layer.objects.active = arm
    arm.select_set(True)
    bpy.ops.object.mode_set(mode="EDIT")
    parent = None
    y = 0.0
    for name, length in (("Upper", upper), ("Lower", lower), ("Child", 1.0)):
        bone = data.edit_bones.new(name)
        bone.head = (0, y, 0)
        y += length
        bone.tail = (0, y, 0)
        bone.roll = 0
        if parent:
            bone.parent = parent
            bone.use_connect = True
        parent = bone
    bpy.ops.object.mode_set(mode="OBJECT")

    driven = arm.pose.bones["Lower"]
    driven.rotation_mode = "XYZ"
    ik = driven.constraints.new("IK")
    ik.chain_count = 2
    ik.iterations = 512
    ik.use_stretch = False
    ik.use_tail = True
    ik.target = target
    ik.pole_target = pole
    ik.pole_angle = 0.0
    return arm, target, pole


def controls(upper, lower):
    """Sweep azimuth, elevation, pole plane and radius without near-collinear poles."""
    inner = abs(upper - lower)
    outer = upper + lower
    for i in range(96):
        azimuth = math.tau * i / 19
        elevation = 1.2 * math.sin(i * 0.71)
        tilt = math.tau * i / 13
        x, y = math.cos(azimuth), math.sin(azimuth)
        c, s = math.cos(elevation), math.sin(elevation)
        axis = (c * x, c * y, s)
        left = (-y, x, 0)
        up = (-s * x, -s * y, c)
        radius = inner + (outer - inner) * (0.2 + 0.67 * (i % 16) / 15)
        kind = 0
        if i % 12 == 11:
            kind, radius = 1, 1.35 * outer
        elif inner and i % 12 == 10:
            kind, radius = -1, 0.5 * inner
        target = tuple(radius * v for v in axis)
        pole = tuple(0.25 * t + 3 * (math.cos(tilt) * a + math.sin(tilt) * b)
                     for t, a, b in zip(target, left, up))
        yield kind, 0.2, target, pole

    for angle in (0.2, 0.0):
        for pole in ((1, 0, 0), (-1, 0, 0), (0, 0, 1), (0, 0, -1)):
            yield 0 if angle else 2, angle, (0, (inner + outer) / 2, 0), pole


def evaluate(rig, angle, target, pole):
    """Return actual control coordinates and evaluated joint positions in armature space."""
    arm, goal, side = rig
    arm.pose.bones["Lower"].rotation_euler.z = angle
    goal.location = target
    side.location = pole
    bpy.context.view_layer.update()
    pose = arm.evaluated_get(bpy.context.evaluated_depsgraph_get()).pose.bones
    head = (0, 0, 0)
    joints = []
    for name in ("Upper", "Lower", "Child"):
        joint = pose[name]
        length = arm.data.bones[name].length
        if math.dist(head, joint.head) > 1e-5 or abs(math.dist(head, joint.tail) - length) > 1e-5:
            raise ValueError(f"Disconnected or stretched {name} at {target} with pole {pole}")
        head = tuple(joint.tail)
        joints.append(head)
    seed = arm.pose.bones["Lower"].rotation_euler.z
    frames = []
    for name in ("Upper", "Lower"):
        bone = pose[name]
        frames.extend(bone.matrix.to_quaternion().normalized())
        frames.extend(bone.tail + bone.matrix.to_3x3() @ Vector((0.1, 0, 0)))
    return seed, tuple(goal.location), tuple(side.location), joints, frames


def deviations(upper, lower, target, pole, joints):
    """Measure Blender's error against sphere intersection geometry for diagnostics only."""
    radius = math.hypot(*target)
    distance = min(upper + lower, max(abs(upper - lower), radius))
    axis = tuple(t / radius for t in target)
    offset = sum(v * p for v, p in zip(axis, pole))
    side = tuple(p - offset * v for v, p in zip(axis, pole))
    along = (upper**2 - lower**2 + distance**2) / (2 * distance)
    scale = math.sqrt(max(0, upper**2 - along**2)) / math.hypot(*side)
    elbow = tuple(along * v + scale * s for v, s in zip(axis, side))
    tip = tuple(distance * v for v in axis)
    child = tuple(t + (t - e) / lower for t, e in zip(tip, elbow))
    return tuple(math.dist(a, b) for a, b in zip((elbow, tip, child), joints))


def capture(path):
    """Write all native samples and print separate errors for each reach category."""
    if not bpy.app.background or "--factory-startup" not in sys.argv:
        raise RuntimeError("Use background Blender with --factory-startup")

    lines = []
    groups = {}
    for upper, lower in ((1.0, 1.0), (1.5, 0.75), (0.75, 1.5)):
        rig = build_arm(upper, lower)
        for kind, angle, target, pole in controls(upper, lower):
            angle, target, pole, joints, frames = evaluate(rig, angle, target, pole)
            row = (len(lines), kind, upper, lower, angle, *target, *pole, *joints[0],
                   *joints[1], *joints[2], *frames)
            if not all(map(math.isfinite, row)):
                raise ValueError(f"Nonfinite coordinates in row {len(lines)}")
            lines.append(" ".join(map(str, row)))
            groups.setdefault(kind, []).append(deviations(upper, lower, target, pole, joints))

    path.write_text("\n".join(lines) + "\n", encoding="ascii")
    print(f"Blender {bpy.app.version_string}, {len(lines)} native IK samples in {path}")
    for kind, errors in sorted(groups.items()):
        worst = " ".join(f"{max(values):.8g}" for values in zip(*errors))
        print(f"kind {kind:2}, n={len(errors):3}, max elbow/tip/child errors {worst}")


def capture_skin(path):
    """Evaluate the same closed gradient-weighted cylinder as the C++ deformation tests."""
    arm, _, _ = build_arm(1, 1)
    upper, lower = (arm.pose.bones[name] for name in ("Upper", "Lower"))
    lower.constraints.remove(lower.constraints[0])
    upper.rotation_mode = "XYZ"
    vertices, faces = [], []
    for i in range(108):
        theta = math.tau * (i % 12) / 12
        vertices.append((0.18 * math.cos(theta), (i // 12) / 4, 0.18 * math.sin(theta)))
        if i < 96:
            right = i + 1 if i % 12 < 11 else i - 11
            faces.append((i, i + 12, right + 12, right))
    faces.extend((tuple(range(12)), tuple(range(107, 95, -1))))
    data = bpy.data.meshes.new("Arm")
    data.from_pydata(vertices, [], faces)
    obj = bpy.data.objects.new("TestSkin", data)
    bpy.context.scene.collection.objects.link(obj)
    groups = [obj.vertex_groups.new(name=name) for name in ("Upper", "Lower")]
    for i, (_, y, _) in enumerate(vertices):
        weight = min(1.0, max(0.0, y - 0.5))
        groups[0].add([i], 1 - weight, 'REPLACE')
        groups[1].add([i], weight, 'REPLACE')
    modifier = obj.modifiers.new(name="Deform", type='ARMATURE')
    modifier.object = arm
    modifier.use_bone_envelopes = False
    modifier.use_vertex_groups = True

    lines = []
    for dual in (False, True):
        modifier.use_deform_preserve_volume = dual
        for i in range(64):
            upper.rotation_euler = (0.25 * math.sin(i), 0.55 * math.cos(i), 0.18 * math.sin(i * 0.3))
            lower.rotation_euler = (0.21 * math.cos(i), 2.95 * math.sin(i * 0.49), 0.48 * math.sin(i))
            bpy.context.view_layer.update()
            result = obj.evaluated_get(bpy.context.evaluated_depsgraph_get()).data
            row = [int(dual), i, *upper.rotation_euler, *lower.rotation_euler]
            for vertex in result.vertices:
                row.extend(vertex.co)
            if len(row) != 332 or not all(map(math.isfinite, row)):
                raise ValueError(f"Invalid skin sample {i}")
            lines.append(" ".join(map(str, row)))
    path.write_text("\n".join(lines) + "\n", encoding="ascii")
    print(f"Recorded {len(lines)} armature modifier samples in {path}")


if __name__ == "__main__":
    args = sys.argv[sys.argv.index("--") + 1:] if "--" in sys.argv else []
    if len(args) not in (1, 2):
        raise SystemExit("Expected -- <ik-output.txt> [skin-output.txt]")
    capture(Path(args[0]))
    if len(args) == 2:
        capture_skin(Path(args[1]))
