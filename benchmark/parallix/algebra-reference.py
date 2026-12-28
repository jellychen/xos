"""Regenerate component-level Warp 1.20.1 references for the C++ dispatch tests."""

from pathlib import Path

import numpy as np
import warp as wp


@wp.kernel
def spatial(t: wp.transform, a: wp.spatial_vector, out: wp.array(dtype=wp.spatial_vector)):
    out[0] = wp.transform_twist(t, a)
    out[1] = wp.transform_wrench(t, a)


@wp.kernel
def edges(p: wp.vec3, q: wp.vec3, a: wp.vec3, b: wp.vec3, epsilon: float, out: wp.array(dtype=wp.vec3)):
    out[0] = wp.closest_point_edge_edge(p, q, a, b, epsilon)


@wp.kernel
def matrices(m: wp.mat33, n: wp.mat33, out: wp.array(dtype=wp.mat33), adj: wp.array(dtype=wp.spatial_matrix)):
    out[0] = wp.identity(n=3, dtype=float)
    out[1] = wp.inverse_approx(m)
    adj[0] = wp.spatial_adjoint(m, n)


@wp.kernel
def replace(t: wp.transform, p: wp.vec3, q: wp.quat, out: wp.array(dtype=wp.transform)):
    x = t
    wp.transform_set_translation(x, p)
    out[0] = x
    y = t
    wp.transform_set_rotation(y, q)
    out[1] = y


@wp.kernel
def decompose(m: wp.mat44, out: wp.array(dtype=float)):
    # Keep scale arithmetic in the CPU kernel at the matrix's declared precision.
    p, q, s = wp.transform_decompose(m)
    for i in range(3):
        out[i] = p[i]
        out[i + 7] = s[i]
    for j in range(4):
        out[j + 3] = q[j]


@wp.kernel
def from_matrix(m: wp.mat44, out: wp.array(dtype=wp.transform)):
    out[0] = wp.transform_from_matrix(m)


@wp.kernel
def rotation(m: wp.mat33, out: wp.array(dtype=wp.quat)):
    out[0] = wp.quat_from_matrix(m)


@wp.kernel
def gaussian(x: wp.array(dtype=float), out: wp.array(dtype=float), operation: int):
    i = wp.tid()
    if operation == 0:
        out[i] = wp.erf(x[i])
    elif operation == 1:
        out[i] = wp.erfc(x[i])
    elif operation == 2:
        out[i] = wp.erfinv(x[i])
    else:
        out[i] = wp.erfcinv(x[i])


def gaussian_cases():
    forward = [-8.0, -3.5, -1.001, -1.0, -0.3, -0.0, 0.25, 0.99, 1.0, 1.001, 2.0, 4.5, 8.0]
    symmetric = [-0.99999994, -0.999, -0.75, -0.1, -0.0, 0.5, 0.75, 0.751, 0.999, 0.99999994]
    probabilities = [1e-30, 1e-10, 1e-7, 0.01, 0.25, 0.9, 1.0, 1.3, 1.75, 1.99999988]
    for op, (name, samples) in enumerate([
        ("erf", forward), ("erfc", forward), ("erfinv", symmetric), ("erfcinv", probabilities)
    ]):
        x = wp.array(samples, dtype=float, requires_grad=True)
        out = wp.zeros_like(x, requires_grad=True)
        with wp.Tape() as tape:
            wp.launch(gaussian, dim=len(samples), inputs=[x, out, op])
        tape.backward(grads={out: wp.ones_like(out)})
        for value, y, gradient in zip(x.numpy(), out.numpy(), x.grad.numpy(), strict=True):
            if not np.all(np.isfinite([y, gradient])):
                raise ArithmeticError(f"Unexpected Warp output for {name}({value})")
            yield f"{name} 1 {value:.9g} 2 {y:.9g} {gradient:.9g}"


def components(value):
    if isinstance(value, tuple):
        return [element for part in value for element in components(part)]
    return np.asarray(value, dtype=np.float32).reshape(-1).tolist()


def generate():
    if wp.__version__ != "1.20.1":
        raise RuntimeError("Expected Warp 1.20.1")
    a = wp.vec3(1, -2, 3)
    b = wp.vec3(4, 5, -6)
    c = wp.vec3(0, 1, 2)
    m = wp.mat33(*a, *b, *c)
    n = wp.mat33(*c, *a, *b)
    q = wp.quat(0, 0, 0.6, 0.8)
    r = wp.quat(0.5, -0.5, 0.5, 0.5)
    t = wp.transform(a, q)
    u = wp.transform(b, r)
    motion = wp.spatial_vector(*a, *b)
    force = wp.spatial_vector(*c, *a)
    transformed = wp.zeros(2, dtype=wp.spatial_vector)
    wp.launch(spatial, dim=1, inputs=[t, motion, transformed])
    matrix = wp.zeros(2, dtype=wp.mat33)
    adjoint = wp.zeros(1, dtype=wp.spatial_matrix)
    wp.launch(matrices, dim=1, inputs=[m, n, matrix, adjoint])
    poses = wp.zeros(2, dtype=wp.transform)
    wp.launch(replace, dim=1, inputs=[t, b, r, poses])
    constructors = {
        "vector": wp.vec3(*a),
        "matrix": wp.mat33(*a, *b, *c),
        "quaternion": wp.quat(*q),
        "transformation": wp.transform(a, q),
        "spatial_vector": wp.spatial_vector(*a, *b),
        "identity": matrix.numpy()[0],
        "inverse_approx": matrix.numpy()[1],
        "spatial_adjoint": adjoint.numpy()[0],
        "transform_set_translation": poses.numpy()[0],
        "transform_set_rotation": poses.numpy()[1],
    }
    xyz = wp.vec3(0.32, -0.67, 0.81)
    axis = wp.vec3(0, 0, 1)
    rotations = [wp.quat_from_axis_angle(v, 2.8) for v in (wp.vec3(1, 0, 0), wp.vec3(0, 1, 0), axis)]
    orders = [(i, j, k) for i in range(3) for j in range(3) for k in range(3) if i != j and j != k]
    scales = [wp.vec3(2, 3, 4), wp.vec3(1, 0, 0.5), wp.vec3(-1, 2, 3)]
    for name, args in [
        ("argmax", (a,)), ("argmin", (a,)), ("argmax", (wp.vec3(1, 1, 0),)),
        ("closest_point_edge_edge", (wp.vec3(0, 0, 0), wp.vec3(2, 0, 0), wp.vec3(1, -1, 1), wp.vec3(1, 1, 1), 1e-6)),
        ("closest_point_edge_edge", (a, b, b, a, 1e-6)),
        ("closest_point_edge_edge", (a, a, a, b, 1e-6)),
        ("closest_point_edge_edge", (a, b, c, c, 1e-6)),
        ("closest_point_edge_edge", (a, a, c, c, 1e-6)),
        ("closest_point_edge_edge", (a, c, b, wp.vec3(7, 8, 9), 1e-6)),
        ("cross", (a, b)), ("cw_div", (a, b)), ("cw_mul", (a, b)), ("dot", (a, b)),
        ("length", (a,)), ("length_sq", (a,)), ("normalize", (a,)),
        ("norm_l1", (a,)), ("norm_l2", (a,)), ("norm_huber", (a, 2.0)),
        ("norm_huber", (a, 6.0)), ("norm_pseudo_huber", (a, 1.5)), ("smooth_normalize", (a, 1.5)),
        ("ddot", (m, n)), ("determinant", (m,)), ("diag", (b,)), ("get_diag", (m,)),
        ("inverse", (m,)), ("outer", (a, b)), ("skew", (a,)), ("trace", (m,)),
        ("transpose", (m,)), ("matrix_from_cols", (a, b, c)), ("matrix_from_rows", (a, b, c)),
        ("quat_identity", ()), ("quat_inverse", (q,)), ("quat_rotate", (q, a)),
        ("quat_rotate_inv", (q, a)), ("quat_rpy", (0.2, 0.4, -0.7)), ("quat_to_matrix", (q,)),
        ("quat_from_axis_angle", (wp.vec3(0, 1, 0), 1.25)), ("quat_slerp", (q, r, 0.35)),
        ("spatial_top", (motion,)), ("spatial_bottom", (motion,)),
        ("spatial_dot", (motion, force)), ("spatial_cross", (motion, force)),
        ("spatial_cross_dual", (motion, force)), ("velocity_at_point", (motion, c)),
        ("transform_twist", (t, motion)), ("transform_wrench", (t, motion)),
        ("transform_identity", ()), ("transform_inverse", (t,)), ("transform_multiply", (t, u)),
        ("transform_point", (t, c)), ("transform_vector", (t, c)), ("transform_get_rotation", (t,)),
        ("transform_get_translation", (t,)),
        ("vector", tuple(a)), ("matrix", tuple([*a, *b, *c])), ("quaternion", tuple(q)),
        ("transformation", (a, q)), ("spatial_vector", (a, b)),
        ("identity", (3,)), ("inverse_approx", (m,)), ("spatial_adjoint", (m, n)),
        ("transform_set_translation", (t, b)), ("transform_set_rotation", (t, r)),
        ("transform_to_matrix", (u,)), ("transform_from_matrix", (wp.transform_to_matrix(t),)),
        *(("transform_compose", (b, q, scale)) for scale in scales),
        *(("transform_decompose", (wp.transform_compose(b, q, scale),)) for scale in scales),
        *(("quat_from_matrix", (wp.quat_to_matrix(v),)) for v in [q, r, *rotations]),
        *(("quat_to_axis_angle", (v,)) for v in [q, -q, wp.quat_identity()]),
        *(("quat_to_rpy", (v,)) for v in [q, wp.quat_rpy(*xyz)]),
        *(("quat_from_euler", (xyz, *order)) for order in orders),
        *(("quat_to_euler", (wp.quat_from_euler(xyz, *order), *order)) for order in orders),
        ("quat_to_euler", (wp.quat_identity(), 0, 1, 0)),
        ("quat_to_euler", (wp.quat(0, 1, 0, 0), 0, 1, 0)),
        *(("quat_twist", (axis, v)) for v in [q, -q, r, wp.quat(1, 0, 0, 0)]),
        *(("quat_twist_angle", (axis, v)) for v in [q, -q, r]),
        *(("quat_twist_angle_signed", (axis, v)) for v in [q, -q, wp.quat_inverse(q)]),
    ]:
        if name in constructors:
            result = constructors[name]
        elif name in ("transform_twist", "transform_wrench"):
            result = transformed.numpy()[int(name == "transform_wrench")]
        elif name == "transform_decompose":
            parts = wp.zeros(10)
            wp.launch(decompose, dim=1, inputs=[*args, parts])
            result = parts.numpy()
        elif name in ("transform_from_matrix", "quat_from_matrix"):
            operation, dtype = (from_matrix, wp.transform) if name == "transform_from_matrix" else (rotation, wp.quat)
            value = wp.zeros(1, dtype=dtype)
            wp.launch(operation, dim=1, inputs=[*args, value])
            result = value.numpy()[0]
        elif name == "closest_point_edge_edge":
            pair = wp.zeros(1, dtype=wp.vec3)
            wp.launch(edges, dim=1, inputs=[*args, pair])
            result = pair.numpy()[0]
        else:
            result = getattr(wp, name)(*args)
        inputs = [x for arg in args for x in components(arg)]
        outputs = components(result)
        data = (len(inputs), *inputs, len(outputs), *outputs)
        yield name + " " + " ".join(format(x, ".9g") for x in data)


if __name__ == "__main__":
    with wp.ScopedDevice("cpu"):
        rows = list(generate())
        rows.extend(gaussian_cases())
    Path(__file__).with_suffix(".txt").write_text("\n".join(rows) + "\n", encoding="ascii")
