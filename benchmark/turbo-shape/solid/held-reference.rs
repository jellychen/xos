//! Rebuild exact SolidCore boundary records without enabling trusted input.
use solidcore_ops::{
    make_box, make_cone, make_cylinder, make_sphere, prism::extrude_planar_regions, Body,
};
use solidcore_record::{Loop2, Plane, Region2, Vec2};
use std::io::{self, BufRead, Write};
use std::time::{Duration, Instant};

fn main() {
    solidcore_ops::session::set_thread_fixes(
        solidcore_kernel::kernel::UpstreamFixes::NAMES
            .iter()
            .copied(),
    )
    .unwrap();
    let mut out = io::BufWriter::new(io::stdout().lock());
    let mut elapsed = Duration::ZERO;
    for line in io::stdin().lock().lines() {
        let q: Vec<f64> = line
            .unwrap()
            .split_whitespace()
            .map(|s| s.parse().unwrap())
            .collect();
        let [kind, x, y, z, a, b, h]: [f64; 7] = q.try_into().unwrap();
        let p = [x, y, z];
        let shape = match kind as usize {
            0 => make_box(p, [a, b, h]),
            1 => make_cylinder(p, a, h),
            2 => make_cone(p, a, b, h),
            3 => make_sphere(p, a),
            k => {
                let rect = |f: f64| {
                    let left = x + f * a;
                    let bottom = y + f * b;
                    let right = x + (1. - f) * a;
                    let top = y + (1. - f) * b;
                    Loop2::polygon(&[
                        Vec2 { x: left, y: bottom },
                        Vec2 {
                            x: right,
                            y: bottom,
                        },
                        Vec2 { x: right, y: top },
                        Vec2 { x: left, y: top },
                    ])
                };
                let region = Region2 {
                    outer: rect(0.),
                    holes: if k == 4 { vec![] } else { vec![rect(0.25)] },
                };
                extrude_planar_regions(&Plane::XY, &[region], z, z + h)
            }
        }
        .unwrap();
        let begin = Instant::now();
        let (src, _) = shape.to_record().unwrap();
        let (copy, _) = Body::from_record(&src, false).unwrap();
        elapsed += begin.elapsed();
        let (rec, _) = copy.to_record().unwrap();
        let m = copy.mass_properties(1e-9).unwrap();
        assert_eq!(src.vertices.len(), rec.vertices.len());
        assert_eq!(src.edges.len(), rec.edges.len());
        assert_eq!(src.faces.len(), rec.faces.len());
        write!(
            out,
            "{} {} {} {} {} {} {} {}",
            rec.faces.len(),
            rec.edges.len(),
            rec.vertices.len(),
            m.volume,
            m.area,
            m.centroid[0],
            m.centroid[1],
            m.centroid[2]
        )
        .unwrap();
        for v in rec.vertices {
            write!(
                out,
                " {} {} {} {}",
                v.point[0], v.point[1], v.point[2], v.tolerance
            )
            .unwrap();
        }
        writeln!(out).unwrap();
    }
    if std::env::args().nth(1).as_deref() == Some("--timing") {
        eprintln!("{}", elapsed.as_nanos());
    }
}
