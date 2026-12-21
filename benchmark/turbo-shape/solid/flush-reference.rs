//! Direct calls to the pinned SolidCore flush contact implementation.
use solidcore_ops::{contact, make_box, make_cone, make_cylinder, prism::extrude_planar_regions};
use solidcore_record::{Loop2, Plane, Region2, Vec2};
use std::io::{self, BufRead, Write};
use std::time::Instant;

fn main() {
    let fixes = solidcore_kernel::kernel::UpstreamFixes::NAMES.iter().copied();
    solidcore_ops::session::set_thread_fixes(fixes).unwrap();
    let mut out = io::BufWriter::new(io::stdout().lock());
    for row in io::stdin().lock().lines() {
        let line = row.unwrap();
        let mut input = line.split_whitespace().map(|s| s.parse::<f64>().unwrap());
        let id = input.next().unwrap() as usize;
        let mut read = || {
            let kind = input.next().unwrap() as usize;
            let origin = std::array::from_fn(|_| input.next().unwrap());
            let [x, y, h] = std::array::from_fn(|_| input.next().unwrap());
            match kind {
                0 => make_box(origin, [x, y, h]),
                1 => make_cylinder(origin, x, h),
                2 => make_cone(origin, x, y, h),
                _ => {
                    let ring = |points: &[(f64, f64)]| {
                        let vertices = points.iter().map(|&(u, v)| Vec2 {
                            x: origin[0] + u * x,
                            y: origin[1] + v * y,
                        }).collect::<Vec<_>>();
                        Loop2::polygon(&vertices)
                    };
                    let region = if kind == 3 {
                        Region2 {
                            outer: ring(&[(0., 0.),(1., 0.),(1., 0.4),(0.4, 0.4),(0.4, 1.),(0., 1.)]),
                            holes: vec![],
                        }
                    } else {
                        Region2 {
                            outer: ring(&[(0., 0.),(1., 0.),(1., 1.),(0., 1.)]),
                            holes: vec![ring(&[(0.2, 0.2),(0.2, 0.8),(0.8, 0.8),(0.8, 0.2)])],
                        }
                    };
                    extrude_planar_regions(&Plane::XY, &[region], origin[2], origin[2] + h)
                }
            }.unwrap()
        };
        let target = read();
        let tool = read();
        let start = Instant::now();
        let result = contact::flush_contact_points(&target, &tool);
        write!(out, "{id} {}", start.elapsed().as_nanos()).unwrap();
        match result {
            Ok(points) => {
                write!(out, " {}", points.len()).unwrap();
                for [x, y, z] in points {
                    write!(out, " {x} {y} {z}").unwrap();
                }
                writeln!(out).unwrap();
            }
            Err(_) => writeln!(out, " -1").unwrap(),
        }
    }
}
