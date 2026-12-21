//! Replay physical face selections against SolidCore's wall scan.
use solidcore_ops::{
    make_cylinder, prism::extrude_planar_regions,
    wall_scan::{wall_scan, WallQuery},
};
use solidcore_record::{Loop2, Plane, Region2, Vec2};
use std::io::{self, BufRead, Write};
use std::time::Instant;

pub fn trial(measure: bool) {
    solidcore_ops::session::set_thread_fixes(
        solidcore_kernel::kernel::UpstreamFixes::NAMES.iter().copied(),
    ).unwrap();
    let mut out = io::BufWriter::new(io::stdout().lock());
    for line in io::stdin().lock().lines() {
        let line = line.unwrap();
        let mut input = line.split_whitespace();
        macro_rules! read {
            ($t:ty) => { input.next().unwrap().parse::<$t>().unwrap() };
        }
        macro_rules! point {
            () => { [read!(f64), read!(f64), read!(f64)] };
        }
        let id = read!(usize);
        let height = read!(f64);
        let rings = read!(usize);
        let body = if rings == 0 {
            make_cylinder([0.; 3], read!(f64), height)
        } else {
            let mut loops = (0..rings).map(|_| {
                let vertices = (0..read!(usize))
                    .map(|_| Vec2 { x: read!(f64), y: read!(f64) })
                    .collect::<Vec<_>>();
                Loop2::polygon(&vertices)
            });
            let part = Region2 { outer: loops.next().unwrap(), holes: loops.collect() };
            extrude_planar_regions(&Plane::XY, &[part], 0., height)
        }.unwrap();
        let (_, order) = body.to_record().unwrap();
        let picks = (0..read!(usize)).map(|_| (point!(), point!())).collect::<Vec<_>>();
        let mut q = WallQuery {
            faces: Vec::new(),
            origin: point!(),
            x: point!(),
            y: point!(),
            section_axis: point!(),
            front: read!(f64),
            reach: read!(f64),
            points: (0..read!(usize)).map(|_| [read!(f64), read!(f64)]).collect(),
            lines: (0..read!(usize))
                .map(|_| ([read!(f64), read!(f64)], [read!(f64), read!(f64)]))
                .collect(),
        };
        assert!(input.next().is_none());
        body.probe(&order, "wall trial", |p| {
            for &(start, dir) in &picks {
                let mut hits = p.ray_hits(start, dir).unwrap();
                hits.sort_by(|a, b| a.distance.total_cmp(&b.distance));
                q.faces.push(hits[0].face.unwrap());
            }
            if measure {
                return;
            }
            let tol = p.zone_tolerance();
            let start = Instant::now();
            let scan = wall_scan(p, &q);
            let ns = start.elapsed().as_nanos();
            write!(out, "{id} {ns} {tol}").unwrap();
            if let Some(s) = scan {
                write!(out, " {} {} {}", s.thickness, s.tube as u8, s.taper as u8).unwrap();
                for (v, exit) in s.points.iter().zip(s.exits) {
                    write!(out, " {} {exit}", *v as u8).unwrap();
                }
                for line in s.lines {
                    write!(out, " {}", line.len()).unwrap();
                    for run in line {
                        write!(out, " {} {}", run.from, run.verdict as u8).unwrap();
                    }
                }
            }
            writeln!(out).unwrap();
        }).unwrap();
        if measure {
            selection(&body, &order, &q, &picks, id, &mut out);
        }
    }
}

/// Measure the selected face with the upstream body methods and the original record order.
fn selection(
    body: &solidcore_ops::Body,
    order: &solidcore_ops::Order,
    q: &WallQuery,
    picks: &[([f64; 3], [f64; 3])],
    id: usize,
    out: &mut impl Write,
) {
    let (start, dir) = picks[0];
    let face = q.faces[0];
    let first = body.face_hits_by_ray(order, start, dir).unwrap();
    let p = first.iter().find(|h| h.face == face).unwrap().point;
    let at = |t: f64| std::array::from_fn(|i| p[i]+t*dir[i]);
    let mut points = vec![start, p, at(0.001), at(-0.001)];
    for xy in &q.points {
        points.push(std::array::from_fn(|i| q.origin[i] + q.x[i]*xy[0] + q.y[i]*xy[1]));
    }
    let tol = 1.0e-5;
    let classes = body.classify_points(&points).unwrap();
    let distances = body.face_distances(order, face, &points).unwrap();
    let hit = body.fire_rays(order, picks).unwrap();
    let normal = body.face_normal_at_point(order, face, p).unwrap().unwrap().value;
    let level = body.face_square_level(order, face, dir, start).unwrap();
    let line = body.face_line_nearest(order, face, at(0.001), dir, tol).unwrap().unwrap();
    let closest = body.closest_to_point(order, &[face], &[], start).unwrap().unwrap();
    let scalar = body.classify_point(p).unwrap();
    let classified = body.classify_points_with_normals(order, &[p], None).unwrap();
    let named = matches!(classified[0], solidcore_ops::ClassifiedPoint::On { face: f, .. } if f == face);
    write!(out, "{id} {} {} {} {} {} {} {} {}",
           scalar as u8, named as u8, first.len(), hit[0].as_ref().unwrap().as_ref().unwrap().distance,
           level.map_or(-1., |v| v.level), level.map_or(-1., |v| v.tolerance),
           closest.distance, body.face_plane_normal(order, face).unwrap().is_some() as u8).unwrap();
    for xyz in [p, normal, line, closest.to] {
        for x in xyz {
            write!(out, " {x}").unwrap();
        }
    }
    for ((v, class), distance) in points.into_iter().zip(classes).zip(distances) {
        let on = body.point_on_face(order, face, v, tol).unwrap().is_some();
        let outline = body.point_within_face_outline(order, face, v, tol).unwrap().is_some();
        let sides = body.material_sides_at(order, v, dir).unwrap();
        write!(out, " {} {} {} {} {} {}", class.unwrap() as u8, distance.unwrap_or(-1.),
               on as u8, outline as u8, sides.negative as u8, sides.positive as u8).unwrap();
    }
    writeln!(out).unwrap();
}
