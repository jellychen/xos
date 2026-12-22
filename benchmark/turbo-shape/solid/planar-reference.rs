//! Reports the public planar face operation and oriented input edge cycles.
use solidcore_ops::sweep::{planar_faces, Curve};
use solidcore_record::brep::{Loop, Surface};
use std::io::{self, BufRead, Write};
use std::time::Instant;

fn main() {
    let timing = std::env::args().nth(1).as_deref() == Some("--time");
    solidcore_ops::session::set_thread_fixes(
        solidcore_kernel::kernel::UpstreamFixes::NAMES
            .iter()
            .copied(),
    )
    .unwrap();
    let mut out = io::BufWriter::new(io::stdout().lock());
    for row in io::stdin().lock().lines() {
        let line = row.unwrap();
        let mut fields = line.split_whitespace().map(|s| s.parse::<f64>().unwrap());
        let n = fields.next().unwrap() as usize;
        let mut curves = Vec::new();
        let mut ends = Vec::new();
        for _ in 0..n {
            let degree = fields.next().unwrap() as usize;
            let points: Vec<[f64; 4]> = (0..=degree)
                .map(|_| std::array::from_fn(|_| fields.next().unwrap()))
                .collect();
            let start = std::array::from_fn(|i| points[0][i]);
            let end = std::array::from_fn(|i| points[degree][i]);
            ends.push((start, end));
            curves.push(if degree == 1 {
                Curve::Line { start, end }
            } else {
                let mut knots = vec![0.; degree + 1];
                knots.resize(2 * degree + 2, 1.);
                Curve::Nurbs {
                    degree,
                    points,
                    knots,
                }
            });
        }
        let start = Instant::now();
        let result = planar_faces(&curves);
        if timing {
            writeln!(
                out,
                "{} {}",
                start.elapsed().as_nanos(),
                result.is_ok() as u8
            )
            .unwrap();
            continue;
        }
        let Some((record, _)) = result.ok().and_then(|b| b.to_record().ok()) else {
            writeln!(out, "0").unwrap();
            continue;
        };
        write!(out, "{}", record.faces.len()).unwrap();
        for face in &record.faces {
            let surface = face.nurbs.as_ref().unwrap_or(&face.surface);
            for j in 0..2 {
                for i in 0..2 {
                    for k in 0..3 {
                        let x = match surface {
                            Surface::Spline { points, .. } => points[i][j][k],
                            Surface::RationalSpline { homogeneous, .. } => homogeneous[i][j][k],
                            Surface::Plane {
                                origin,
                                u_axis,
                                v_axis,
                            } => {
                                origin[k]
                                    + face.domain[0][i] * u_axis[k]
                                    + face.domain[1][j] * v_axis[k]
                            }
                            _ => panic!(),
                        };
                        write!(out, " {x}").unwrap();
                    }
                }
            }
            write!(out, " {}", face.loops.len()).unwrap();
            for ring in &face.loops {
                let Loop::Edges { edges } = ring else {
                    panic!()
                };
                write!(out, " {}", edges.len()).unwrap();
                for e in edges {
                    let [a, b] = record.edges[e.edge as usize]
                        .vertices
                        .map(|i| record.vertices[i as usize].point);
                    let line = matches!(
                        record.edges[e.edge as usize].curve,
                        solidcore_record::brep::Curve::Line { .. }
                    );
                    let near = |p: [f64; 3], q: [f64; 3]| {
                        p.into_iter().zip(q).all(|(x, y)| (x - y).abs() <= 1.0e-10)
                    };
                    let id = ends
                        .iter()
                        .enumerate()
                        .position(|(j, &(p, q))| {
                            near(p, a)
                                && near(q, b)
                                && line == matches!(curves[j], Curve::Line { .. })
                        })
                        .map(|i| 1 + i as i32)
                        .expect("Missing input edge");
                    write!(out, " {}", if e.forward { id } else { -id }).unwrap();
                }
            }
        }
        writeln!(out).unwrap();
    }
}
