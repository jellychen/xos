//! Read the public SolidCore region results and the pinned SolidCraft offset routine.

use solidcore_ops::prism::{self, RegionPlace};
use solidcore_record::{Loop2, Plane, Region2, Seg2, Vec2, Vec3};
use std::f64::consts::PI;
use std::io::{self, BufRead, Write};

#[allow(dead_code)]
mod walls {
    use cad_geom::det::DetMath;
    use cad_geom::loop_corner::{arc_between, circles_cross, moved_corner, opening_corner};
    use cad_geom::prelude::*;
    use solidcore_record::{Loop2, Seg2, Vec2};
    #[derive(Clone, Copy, PartialEq)]
    pub(crate) enum DraftCorner {
        PreserveCurvature,
        Round,
        Tangent,
    }
    pub enum KernelError {
        Failed(String),
        Invalid(String),
    }
    type Result<T> = std::result::Result<T, KernelError>;
    include!(env!("TS_WALL_OFFSET"));
}

fn read(n: i32, next: &mut impl FnMut() -> f64) -> Loop2 {
    if n > 0 {
        return Loop2::polygon(
            &(0..n)
                .map(|_| Vec2::new(next(), next()))
                .collect::<Vec<_>>(),
        );
    }
    let (x, y, r) = (next(), next(), next());
    let (a, b, c, d) = (
        Vec2::new(x, y - r),
        Vec2::new(x + r, y - r),
        Vec2::new(x + r, y + r),
        Vec2::new(x, y + r),
    );
    let segs = match n {
        0 => return Loop2::circle(Vec2::new(x, y), r),
        -1 => vec![
            Seg2::Line { a, b },
            Seg2::Arc {
                center: Vec2::new(x + r, y),
                radius: r,
                start: -0.5 * PI,
                sweep: PI,
            },
            Seg2::Line { a: c, b: d },
            Seg2::Arc {
                center: Vec2::new(x, y),
                radius: r,
                start: 0.5 * PI,
                sweep: PI,
            },
        ],
        -2 => vec![
            Seg2::Cubic {
                p0: a,
                p1: b,
                p2: c,
                p3: d,
            },
            Seg2::Line { a: d, b: a },
        ],
        _ => vec![
            Seg2::Conic {
                a,
                apex: Vec2::new(x + r, y),
                b: d,
                w: 0.5,
            },
            Seg2::Line { a: d, b: a },
        ],
    };
    Loop2 { segs }
}

fn regions(out: &mut impl Write, r: &[Region2]) {
    write!(out, " {}", r.len()).unwrap();
    for region in r {
        write!(out, " {}", region.holes.len()).unwrap();
        for lp in std::iter::once(&region.outer).chain(&region.holes) {
            write!(out, " {}", lp.segs.len()).unwrap();
            for segment in &lp.segs {
                let Seg2::Line { a, .. } = segment else {
                    panic!("curved polygon edge")
                };
                write!(out, " {} {}", a.x, a.y).unwrap();
            }
        }
    }
}

fn main() {
    solidcore_ops::session::set_thread_fixes(
        solidcore_kernel::kernel::UpstreamFixes::NAMES
            .iter()
            .copied(),
    )
    .unwrap();
    let mut out = io::BufWriter::new(io::stdout().lock());
    for row in io::stdin().lock().lines() {
        let row = row.unwrap();
        let mut data = row.split_whitespace().map(|s| s.parse::<f64>().unwrap());
        let mut next = || data.next().unwrap();
        let n = next() as i32;
        let outer = read(n, &mut next);
        let m = next() as i32;
        let holes = if m > 0 {
            vec![read(m, &mut next)]
        } else {
            vec![]
        };
        let a = Region2 { outer, holes };
        let b = Region2 {
            outer: read(4, &mut next),
            holes: vec![],
        };
        let p = Vec2::new(next(), next());
        let d = Vec2::new(next(), next());
        let (distance, z, h) = (next(), next(), next());
        let mut vec3 = || Vec3::new(next(), next(), next());
        let plane = Plane {
            origin: vec3(),
            x: vec3(),
            y: vec3(),
        };
        let place = match prism::region_place(&a, p).unwrap() {
            RegionPlace::Inside => 0,
            RegionPlace::Outside => 1,
            RegionPlace::Boundary => 2,
        };
        let reach = prism::region_reach_lower(&a, p, d).unwrap();
        let projected = prism::region_reach_lower_projected(
            &a,
            p,
            plane.x.into(),
            plane.y.into(),
            [d.x, d.y, 0.75],
        )
        .unwrap();
        let overlap = prism::regions_overlap(&a, &b, 0.001).map_or(-1, i32::from);
        let reverse = prism::regions_overlap(&b, &a, 0.001).map_or(-1, i32::from);
        write!(out, "{place} {reach} {projected} {overlap} {reverse} |").unwrap();
        if n >= -1 {
            if let Ok(moved) = walls::offset_loop(&a.outer, distance) {
                write!(out, " {}", moved.len()).unwrap();
                for segment in moved {
                    match segment {
                        None => write!(out, " 0"),
                        Some(Seg2::Line { a, b }) => {
                            write!(out, " 1 {} {} {} {}", a.x, a.y, b.x, b.y)
                        }
                        Some(Seg2::Arc {
                            center,
                            radius,
                            start,
                            sweep,
                        }) => write!(out, " 2 {} {} {radius} {start} {sweep}", center.x, center.y),
                        _ => unreachable!(),
                    }
                    .unwrap();
                }
            }
        }
        if n <= 0 {
            writeln!(out).unwrap();
            continue;
        }
        let body = prism::extrude_planar_regions(&Plane::XY, &[a], z, z + h).unwrap();
        let (_, order) = body.to_record().unwrap();
        let on = prism::planar_faces_on(&body, &order, &plane, 1e-6).unwrap();
        write!(out, " | {}", on.len()).unwrap();
        for f in on {
            write!(
                out,
                " | {} {} {} {}",
                f.face, f.outward.x, f.outward.y, f.outward.z
            )
            .unwrap();
            regions(&mut out, &f.regions);
        }
        let group = prism::parallel_faces(&body, &plane).unwrap();
        write!(
            out,
            " | {} {} {} {}",
            group.walls,
            group.other,
            group.tolerance,
            group.faces.len()
        )
        .unwrap();
        for f in group.faces {
            write!(out, " | {} {}", f.level, u8::from(f.up)).unwrap();
            regions(&mut out, &f.regions);
        }
        write!(out, " |").unwrap();
        match prism::plane_section_regions(&body, &plane, 1e-6) {
            Ok(section) => regions(&mut out, &section),
            Err(_) => write!(out, " -1").unwrap(),
        }
        writeln!(out).unwrap();
    }
}
