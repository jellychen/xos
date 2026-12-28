"""Produce CPU reference values with the unmodified Warp 1.20.1 package."""

from pathlib import Path

import warp as wp


@wp.kernel
def sample(output: wp.array2d(dtype=wp.float32)):
    i = wp.tid()
    state = wp.rand_init(12345, i)
    output[i, 0] = wp.randf(state)
    output[i, 1] = wp.randf(state)
    output[i, 2] = wp.randn(state)
    output[i, 3] = float(wp.randu(state) % wp.uint32(65536))
    point = wp.sample_unit_sphere_surface(state)
    output[i, 4] = point[0]
    output[i, 5] = point[1]
    output[i, 6] = point[2]


@wp.kernel
def query(mesh: wp.uint64, output: wp.array2d(dtype=wp.float32)):
    i = wp.tid()
    origin = wp.vec3(float(i) - 1.0, 0.0, 0.0)
    ray = wp.vec3(0.0, 0.0, 1.0)
    hit = wp.mesh_query_ray(mesh, origin, ray, 10.0)
    output[i, 0] = wp.where(hit.result, hit.t, -1.0)
    output[i, 1] = wp.where(hit.result, float(hit.face), -1.0)
    output[i, 2] = wp.where(hit.result, hit.u, 0.0)
    output[i, 3] = wp.where(hit.result, hit.v, 0.0)


@wp.kernel
def square_sine(x: wp.array(dtype=wp.float32), y: wp.array(dtype=wp.float32)):
    i = wp.tid()
    y[i] = x[i] * x[i] + wp.sin(x[i])


@wp.kernel
def polynomial(x: wp.array(dtype=wp.float32), y: wp.array(dtype=wp.float32)):
    i = wp.tid()
    y[i] = x[i] * x[i] + 0.5 * x[i]


@wp.kernel
def rigid(output: wp.array2d(dtype=wp.float32)):
    i = wp.tid()
    angle = float(i) * 0.125
    q = wp.quat_rpy(angle, -angle * 0.25, 0.25)
    pose = wp.transform(wp.vec3(2.0, -1.0, 0.5), q)
    a = wp.vec3(1.0, 0.5, -0.25)
    b = wp.vec3(-0.5, 1.0, 0.0)
    point = wp.transform_point(pose, a)
    motion = wp.transform_twist(pose, wp.spatial_vector(a, b))
    force = wp.transform_wrench(pose, wp.spatial_vector(b, a))
    output[i, 0] = point[0]
    output[i, 1] = point[1]
    output[i, 2] = point[2]
    output[i, 3] = wp.spatial_bottom(motion)[1]
    output[i, 4] = wp.spatial_top(force)[0]
    output[i, 5] = wp.spatial_dot(motion, force)
    output[i, 6] = wp.velocity_at_point(motion, b)[2]


@wp.kernel
def accelerate(
    velocity: wp.array(dtype=wp.float32),
    acceleration: wp.array(dtype=wp.float32),
    dt: float,
    counter: wp.array(dtype=wp.int32),
):
    i = wp.tid()
    velocity[i] += acceleration[i] * dt
    wp.atomic_add(counter, 0, 1)


@wp.kernel
def advance(
    position: wp.array(dtype=wp.float32),
    velocity: wp.array(dtype=wp.float32),
    dt: float,
    counter: wp.array(dtype=wp.int32),
):
    i = wp.tid()
    position[i] += velocity[i] * dt
    wp.atomic_add(counter, 0, 1)


def generate():
    """Return rows in the same order as the C++ numerical checks."""
    if wp.__version__ != "1.20.1":
        raise RuntimeError("Reference requires warp-lang==1.20.1")
    with wp.ScopedDevice("cpu"):
        samples = wp.zeros((16, 7), dtype=wp.float32)
        wp.launch(sample, dim=16, inputs=[samples])
        yield from samples.numpy()
        points = wp.array(
            [(-0.8, -1, 3), (0.8, -1, 3), (0, 1, 3),
             (-0.8, -1, 2), (0.8, -1, 2), (0, 1, 2),
             (0.2, -1, 5), (1.8, -1, 5), (1, 1, 5)],
            dtype=wp.vec3,
        )
        mesh = wp.Mesh(points, wp.array(list(range(9)), dtype=wp.int32))
        hits = wp.zeros((4, 4), dtype=wp.float32)
        wp.launch(query, dim=4, inputs=[mesh.id, hits])
        yield from hits.numpy()
        transformed = wp.zeros((4, 7), dtype=wp.float32)
        wp.launch(rigid, dim=4, inputs=[transformed])
        yield from transformed.numpy()
        x = wp.array([-1.5, -0.25, 0.0, 0.5, 1.25], dtype=wp.float32, requires_grad=True)
        y = wp.zeros_like(x, requires_grad=True)
        z = wp.zeros_like(x, requires_grad=True)
        with wp.Tape() as tape:
            wp.launch(square_sine, dim=5, inputs=[x], outputs=[y])
            wp.launch(polynomial, dim=5, inputs=[y], outputs=[z])
        tape.backward(grads={z: wp.ones_like(z, requires_grad=False)})
        yield z.numpy()
        yield x.grad.numpy()
        velocity = wp.array([0, 1, -2, 3], dtype=wp.float32)
        position = wp.array([1, 2, 3, 4], dtype=wp.float32)
        counter = wp.zeros(1, dtype=wp.int32)
        for dt, force in [(0.5, [2, 4, -1, 0]), (0.25, [0, -2, 3, 1])]:
            acceleration = wp.array(force, dtype=wp.float32)
            wp.launch(accelerate, dim=4, inputs=[velocity, acceleration, dt, counter])
            wp.launch(advance, dim=4, inputs=[position, velocity, dt, counter])
            yield velocity.numpy()
            yield position.numpy()
            yield counter.numpy()


if __name__ == "__main__":
    rows = [" ".join(format(float(x), ".9g") for x in row) for row in generate()]
    Path(__file__).with_name("reference.txt").write_text("\n".join(rows) + "\n", encoding="ascii")
