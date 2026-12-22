//! Replay the original analytic comparison, extrusion and sketch frame code.
use cad_geom::plane_geom::PlaneGeom;
use solidcore_ops::{
    extended_levels::{extended_levels, Carried},
    face_surface::{same_surface, Analytic},
};
use solidcore_record::{Plane, Vec3};
use std::io::{self, BufRead, Write};

type P = [f64; 3];

fn label(kind: u8, p: P, z: P, r: f64, t: f64, h: f64) -> Analytic {
    match kind {
        0 => Analytic::Plane {
            point: p,
            normal: z,
        },
        1 => Analytic::Cylinder {
            origin: p,
            axis: z,
            radius: r,
        },
        2 => Analytic::Cone {
            apex: p,
            axis: z,
            half_angle: h,
        },
        3 => Analytic::Sphere {
            centre: p,
            radius: r,
        },
        _ => Analytic::Torus {
            centre: p,
            axis: z,
            major: r,
            minor: t,
        },
    }
}

fn support(kind: u8, p: P, z: P, r: f64, t: f64, h: f64, exact: bool) -> Carried {
    match kind {
        0 => Carried::Plane {
            point: p,
            normal: z,
        },
        1 => Carried::Cylinder {
            origin: p,
            axis: z,
            radius: r,
        },
        2 => Carried::Cone {
            apex: p,
            axis: z,
            half_angle: h,
        },
        3 => Carried::Sphere {
            center: p,
            radius: r,
        },
        _ if exact => Carried::TorusAbout {
            center: p,
            axis: z,
            major: r,
            minor: t,
        },
        _ => Carried::Torus {
            center: p,
            major: r,
            minor: t,
        },
    }
}

fn bodies() {
    use solidcore_ops::{
        axial_section::{self as ax, AxialPiece, CommonAxis, Revolved},
        face_surface::{walls_draft_to, Draft},
        make_cone, make_cylinder,
    };
    for (i, line) in io::stdin().lock().lines().enumerate() {
        let row = line.unwrap();
        let fields: Vec<f64> = row.split_whitespace().map(|s| s.parse().unwrap()).collect();
        let [x, y, z, r, s, h, az, dz, lo, hi, near, far, lean, u, v, x1, y1, x2, y2]: [f64; 19] =
            fields.try_into().unwrap();
        let check = |a: f64, b: f64| assert!((a - b).abs() < 1.0e-9, "{i}: {a} vs {b}");
        let p = [x, y, z];
        let k = [0., 0., 1.];
        let body = if r == s {
            make_cylinder(p, r, h)
        } else {
            make_cone(p, r, s, h)
        }
        .unwrap();
        let (record, order) = body.to_record().unwrap();
        let mut angles = vec![];
        for f in 0..record.faces.len() {
            if let Some(draft) = walls_draft_to(&body, &order, &record, f) {
                let Draft::Along(a) = draft else {
                    panic!("mixed walls at {i}")
                };
                angles.push(a);
            }
        }
        assert_eq!(angles.len(), 2);
        angles.sort_by(f64::total_cmp);
        check(angles[0], lo.min(hi));
        check(angles[1], lo.max(hi));
        let wall = if r == s {
            Revolved::Cylinder {
                origin: p,
                axis: k,
                radius: r,
            }
        } else {
            Revolved::Cone {
                apex: [x, y, z - r * h / (s - r)],
                axis: [0., 0., (s - r).signum()],
                half_angle: ((s - r).abs() / h).atan(),
            }
        };
        let l = r.max(s);
        let corners = vec![[x - l, y - l, z], [x + l, y + l, z + h]];
        let CommonAxis::About { origin, axis, by } = ax::common_axis(
            &[
                (
                    Some(Revolved::Plane {
                        point: p,
                        normal: k,
                    }),
                    corners.clone(),
                ),
                (Some(wall.clone()), corners.clone()),
            ],
            1.0e-5,
        ) else {
            panic!("axis at {i}")
        };
        assert_eq!(by, 1);
        check(origin[2], az);
        check(axis[2], dz);
        let cuts = [
            [x + u * r, y + v * r, z],
            [x - u * r, y - v * r, z],
            [x + u * s, y + v * s, z + h],
            [x - u * s, y - v * s, z + h],
        ];
        let pieces = ax::axial_section(&wall, p, [v, -u, 0.], &corners, 2.0e-5, &cuts, |q| {
            Ok::<_, ()>(q[2] >= z - 1.0e-9 && q[2] <= z + h + 1.0e-9)
        })
        .unwrap()
        .unwrap();
        assert_eq!(pieces.len(), 2);
        let mut used = [false, false];
        for piece in pieces {
            let AxialPiece::Line { start, end } = piece else {
                panic!("not a line at {i}")
            };
            let a = if start[2] < end[2] { start } else { end };
            check(a[2], z);
            let j = [[x1, y1], [x2, y2]]
                .iter()
                .position(|q| (a[0] - q[0]).hypot(a[1] - q[1]) < 1.0e-9)
                .unwrap();
            assert!(!used[j]);
            used[j] = true;
        }
        let spread =
            ax::spread_about_axis(p, [0., 0., 2.], &cuts, &[[1., 0., (r - s) / h]]).unwrap();
        check(spread.near, near);
        check(spread.far, far);
        check(spread.lean, lean);
        println!("ok");
    }
}

fn main() {
    if std::env::args().nth(1).as_deref() == Some("--body") {
        return bodies();
    }
    let mut out = io::BufWriter::new(io::stdout().lock());
    for line in io::stdin().lock().lines() {
        let row = line.unwrap();
        let mut it = row.split_whitespace().map(|s| s.parse::<f64>().unwrap());
        let mut read = || it.next().unwrap();
        let (a, b) = (read() as u8, read() as u8);
        let [p, z, q, k, start, dir]: [P; 6] = std::array::from_fn(|_| [read(), read(), read()]);
        let [r, t, h, s, u, v, tol, reach] = std::array::from_fn(|_| read());
        let same = same_surface(
            label(a, p, z, r, t, h),
            label(b, q, k, s, u, v),
            tol,
            [-reach; 3],
            [reach; 3],
        )
        .unwrap();
        write!(out, "{}", same as u8).unwrap();
        let point = |p: P| Vec3::new(p[0], p[1], p[2]);
        let arr = |p: Vec3| [p.x, p.y, p.z];
        let frame = Plane::from_normal(point(start), point(dir)).unwrap();
        for mode in 0..3 {
            let form = support(a, p, z, r, t, h, mode != 0);
            let values = if mode == 2 {
                extended_levels(&form, start, arr(frame.x), arr(frame.y), &[start])
            } else {
                extended_levels(&form, [0.; 3], [1., 0., 0.], [0., 1., 0.], &[start, q])
            }
            .unwrap();
            write!(out, " {}", values.len()).unwrap();
            for x in values {
                write!(out, " {x}").unwrap();
            }
        }
        writeln!(out).unwrap();
    }
}
