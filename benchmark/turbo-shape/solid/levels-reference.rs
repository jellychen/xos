//! Measure exact SolidCore boxes and prisms, including their sketch and section frames.

use cad_geom::{plane_geom::PlaneGeom, vec_geom::Vec3Geom};
use solidcore_ops::{make_box, prism::extrude_planar_regions, section_corners::reach_past};
use solidcore_ops::{face_surface::Analytic, pull_side::{Catch, Lie, Pull}};
use solidcore_record::{brep::Surface, Loop2, Plane, Region2, Vec2, Vec3};
use std::io::{self, BufRead, Write};

fn main() {
    let fixes = solidcore_kernel::kernel::UpstreamFixes::NAMES.iter().copied();
    solidcore_ops::session::set_thread_fixes(fixes).unwrap();
    let mut out = io::BufWriter::new(io::stdout().lock());
    for row in io::stdin().lock().lines() {
        let line = row.unwrap();
        let mut data = line.split_whitespace().map(|s| s.parse::<f64>().unwrap());
        let n = data.next().unwrap() as usize;
        let z = data.next().unwrap();
        let h = data.next().unwrap();
        let points = (0..n)
            .map(|_| Vec2 { x: data.next().unwrap(), y: data.next().unwrap() })
            .collect::<Vec<_>>();
        let mut read = || Vec3::new(data.next().unwrap(), data.next().unwrap(), data.next().unwrap());
        let origin = read();
        let dir = read();
        let cutoff = data.next().unwrap();
        let frame = Plane::from_normal(origin, dir).unwrap();
        let body = if n == 2 {
            make_box([points[0].x, points[0].y, z], [points[1].x, points[1].y, h])
        } else {
            let region = Region2 { outer: Loop2::polygon(&points), holes: vec![] };
            extrude_planar_regions(&Plane::XY, &[region], z, z + h)
        }.unwrap();
        let (lo, hi) = body.bounds().unwrap();
        let x: [f64; 3] = frame.x.into();
        let y: [f64; 3] = frame.y.into();
        let mut span = body.levels_along(origin.into(), x, y).unwrap();
        let normal = frame.normal().normalized().unwrap();
        let axes: [f64; 3] = normal.into();
        let at: [f64; 3] = origin.into();
        for i in 0..3 {
            if (axes[i].abs() - 1.).abs() <= 1e-12 &&
                (0..3).all(|j| i == j || axes[j].abs() <= 1e-12) {
                span = if axes[i] > 0. { [lo[i] - at[i], hi[i] - at[i]] }
                    else { [-(hi[i] - at[i]), -(lo[i] - at[i])] };
            }
        }
        let mut bounds = [f64::INFINITY, f64::NEG_INFINITY];
        for mask in 0..8 {
            let corner = Vec3::new([lo[0], hi[0]][mask & 1],
                [lo[1], hi[1]][(mask >> 1) & 1], [lo[2], hi[2]][mask >> 2]);
            let level = frame.height(corner);
            bounds = [bounds[0].min(level), bounds[1].max(level)];
        }
        let (record, order) = body.to_record().unwrap();
        let witness = record.vertices.iter()
            .any(|p| frame.height(Vec3::from(p.point)) > cutoff);
        let past = bounds[1] > cutoff && (witness || span[1] > cutoff);
        let over = reach_past(&body, origin, dir).unwrap();
        for v in x.into_iter().chain(y).chain(span).chain(bounds).chain([over]) {
            write!(out, "{v} ").unwrap();
        }
        let surfaces = record.faces.iter().map(|face| {
            let Surface::Plane { origin, u_axis, v_axis } = &face.surface else {
                panic!("nonplanar input")
            };
            let normal = Vec3::from(*u_axis).cross(Vec3::from(*v_axis)).normalized().unwrap();
            let point = normal * normal.dot(Vec3::from(*origin));
            Some(Analytic::Plane { normal: normal.into(), point: point.into() })
        }).collect::<Vec<_>>();
        let pull = Pull {origin: at, direction: dir.into(), on_plane: 1.0e-7,
            size: (Vec3::from(lo)-Vec3::from(hi)).len()};
        let on = body.faces_on_plane(&order, &surfaces, &pull).unwrap().faces.unwrap();
        let facts = body.pull_side(&order, &surfaces, &pull).unwrap().faces;
        write!(out, "{} {} {} {} {}", u8::from(past), on.count(), on.along, on.against, facts.len()).unwrap();
        for face in &facts {
            let lie = match face.lie { Lie::Along => 0, Lie::Across => 1, Lie::Other => 2, _ => unreachable!() };
            assert!(face.tangent.is_empty() && !face.full_round && face.plane.is_some());
            let group = facts.iter().filter(|f| face.plane == f.plane).count();
            let [a,b] = face.normals.unwrap();
            write!(out, " {} {} {} {a} {b}", lie, u8::from(face.catch == Catch::Overhang), group).unwrap();
        }
        write!(out, " {}", record.vertices.len()).unwrap();
        for vertex in &record.vertices {
            for value in vertex.point {
                write!(out, " {value}").unwrap();
            }
        }
        writeln!(out).unwrap();
    }
}
