//! Direct evaluation of the SolidCore record and sweep APIs on the shared numerical stream.
use solidcore_ops::{
    eval_curve::ExactCurve, eval_surface::ExactSurface, profile::seg_spans, sweep::Curve as Piece,
};
use solidcore_record::{
    brep::{Curve, Frame, Surface},
    Seg2, Vec2,
};
use std::io::{self, BufRead, Write};

fn evaluate([kind, x, y, z, r, w, t, u, v, lo, hi]: [f64; 11]) -> Vec<f64> {
    let k = kind as usize;
    let mut out = Vec::new();
    if k < 5 {
        let p: [Vec2; 10] = std::array::from_fn(|i| Vec2 {
            x: x + i as f64 * r,
            y: y + (i * i) as f64 * w,
        });
        let s = match k {
            0 => Seg2::Line { a: p[0], b: p[1] },
            1 => Seg2::Arc {
                center: p[0],
                radius: r,
                start: lo,
                sweep: hi - lo,
            },
            2 => Seg2::Cubic {
                p0: p[0],
                p1: p[1],
                p2: p[2],
                p3: p[3],
            },
            3 => Seg2::Conic {
                a: p[0],
                apex: p[1],
                b: p[2],
                w,
            },
            _ => Seg2::Bezier {
                p,
                n: 4 + (t * 6.) as u8,
            },
        };
        if let Some(spans) = seg_spans(&s) {
            out.push(spans.len() as f64);
            for span in spans {
                out.push(span.len() as f64);
                out.extend(span.into_iter().flatten());
            }
        }
        return out;
    }
    let origin = [x, y, z];
    let dx = [1., 0., 0.];
    let dy = [0., 1., 0.];
    let dz = [0., 0., 1.];
    let frame = Frame {
        origin,
        x_axis: dx,
        y_axis: dy,
    };
    let knots = vec![0., 0., 0., 1., 1., 1.];
    let homogeneous = vec![
        [x + r, y, z, 1.],
        [(x + r) * w, (y + r) * w, (z + 1.) * w, w],
        [x, y + r, z + 2., 1.],
    ];
    let spline = Curve::RationalSpline {
        knots: knots.clone(),
        homogeneous,
    };
    let points = vec![
        origin,
        [x + r, y, z],
        [x + r, y + r, z + 1.],
        [x, y + r, z + 2.],
    ];
    if k < 12 {
        let c = match k {
            5 => Curve::Line {
                start: origin,
                end: points[2],
            },
            6 => Curve::Polyline { points },
            7 => Curve::Circle { frame, radius: r },
            8 => Curve::Ellipse {
                frame,
                radii: [r, w],
            },
            9 => spline,
            _ => Curve::SurfaceIntersection {
                surfaces: [
                    Box::new(Surface::Plane {
                        origin,
                        u_axis: dx,
                        v_axis: dy,
                    }),
                    Box::new(if k == 10 {
                        Surface::Plane {
                            origin,
                            u_axis: dx,
                            v_axis: dz,
                        }
                    } else {
                        Surface::Cylinder { frame, radius: r }
                    }),
                ],
                leader: Box::new(Curve::Polyline {
                    points: vec![
                        [
                            if k == 10 && t > 0.1 { x } else { x + r },
                            y + 0.01,
                            z + 0.02,
                        ],
                        [x + r, y + r, z - 0.01],
                    ],
                }),
                tolerance: 1e-7,
            },
        };
        let curve = ExactCurve::read(&c).unwrap();
        if let Some(p) = curve.point(t) {
            out.extend([1., p.x, p.y, p.z]);
        } else {
            out.push(0.);
        }
        if let Some((p, d)) = curve.derivs(t) {
            out.extend([1., p.x, p.y, p.z, d.x, d.y, d.z]);
        } else {
            out.push(0.);
        }
        if let Ok(pieces) = Piece::from_record(&c, [lo, hi]) {
            out.push(pieces.len() as f64);
            for piece in pieces {
                match piece {
                    Piece::Line { start, end } => {
                        out.push(1.);
                        out.extend(start);
                        out.extend(end);
                    }
                    Piece::Arc {
                        center,
                        axis,
                        reference,
                        radius,
                        start,
                        end,
                    } => {
                        out.push(2.);
                        out.extend(center);
                        out.extend(axis);
                        out.extend(reference);
                        out.extend([radius, start, end]);
                    }
                    Piece::Nurbs {
                        degree,
                        points,
                        knots,
                    } => {
                        out.extend([3., degree as f64, points.len() as f64]);
                        for [x, y, z, w] in points {
                            out.extend([x * w, y * w, z * w, w]);
                        }
                        out.extend(knots);
                    }
                }
            }
        } else {
            out.push(0.);
        }
        return out;
    }
    let s = match k {
        12 => Surface::PlaneThrough {
            origin,
            u_point: [x + r, y, z],
            v_point: [x + w, y + 1., z + w],
        },
        13 => Surface::Cylinder { frame, radius: r },
        14 => Surface::Cone {
            frame,
            radius_at_origin: r,
            half_angle: t,
        },
        15 => Surface::Sphere { frame, radius: r },
        16 => Surface::Torus {
            frame,
            major_radius: r,
            minor_radius: w,
            tube_start: t,
        },
        17 => Surface::RationalSpline {
            u_knots: knots,
            v_knots: vec![0., 0., 1., 1.],
            homogeneous: (0..3)
                .map(|i| {
                    (0..2)
                        .map(|j| {
                            let a = if i == 1 { w } else { 1. };
                            [
                                (x + i as f64) * a,
                                (y + j as f64) * a,
                                (z + (i * j) as f64 * r) * a,
                                a,
                            ]
                        })
                        .collect()
                })
                .collect(),
        },
        _ => Surface::PlacedRevolution {
            profile: Box::new(spline),
            origin,
            axis: dz,
            forward: k == 18,
            matrix: [
                [1., 0., 0., 0.],
                [0., 1., 0., 0.],
                [0., 0., 1., 0.],
                [w, 0., 0., 1.],
            ],
        },
    };
    let surface = ExactSurface::new(&s).unwrap();
    let domain = surface.domain();
    for i in 0..2 {
        let (a, b) = domain.range[i].unwrap_or((0., 0.));
        out.extend([a, b, domain.period[i].unwrap_or(0.)]);
    }
    let p = surface.point([u, v]).unwrap();
    out.extend([p.x, p.y, p.z]);
    let (p, a, b) = surface.derivs(u, v).unwrap();
    out.extend([p.x, p.y, p.z, a.x, a.y, a.z, b.x, b.y, b.z]);
    if let Some(ds) = surface.partials(u, v) {
        for (i, row) in ds.iter().enumerate() {
            for d in &row[..5 - i] {
                out.extend([d.x, d.y, d.z]);
            }
        }
    }
    if let Some(uv) = surface.project(p, Some([u, v]), 1e-7) {
        out.extend(uv);
    }
    out
}

fn main() {
    solidcore_ops::session::set_thread_fixes(
        solidcore_kernel::kernel::UpstreamFixes::NAMES
            .iter()
            .copied(),
    )
    .unwrap();
    let mut out = io::BufWriter::new(io::stdout().lock());
    for line in io::stdin().lock().lines() {
        let line = line.unwrap();
        let mut fields = line.split_whitespace().map(|v| v.parse().unwrap());
        for v in evaluate(std::array::from_fn(|_| fields.next().unwrap())) {
            write!(out, "{v:.17e} ").unwrap();
        }
        writeln!(out).unwrap();
    }
}
