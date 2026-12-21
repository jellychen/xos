//! Compare prepared SolidCore record and probe queries in world coordinates.
use solidcore_ops::{make_box, make_cone, make_cylinder, prism::extrude_planar_regions, query::Query};
use solidcore_record::{Loop2, Plane, Region2, Vec2, Vec3};
use std::io::{self, BufRead, Write};
use std::time::Instant;

fn v(p: [f64; 3]) -> Vec3 { Vec3 { x: p[0], y: p[1], z: p[2] } }
fn xyz(p: Vec3) -> [f64; 3] { [p.x, p.y, p.z] }
fn dist(a: Vec3, b: Vec3) -> f64 { ((a.x-b.x).powi(2) + (a.y-b.y).powi(2) + (a.z-b.z).powi(2)).sqrt() }

pub fn trial(timing: bool) {
    solidcore_ops::session::set_thread_fixes(solidcore_kernel::kernel::UpstreamFixes::NAMES.iter().copied()).unwrap();
    let mut out = io::BufWriter::new(io::stdout().lock());
    for line in io::stdin().lock().lines() {
        let line = line.unwrap();
        let mut it = line.split_whitespace().map(|x| x.parse::<f64>().unwrap());
        macro_rules! next {() => { it.next().unwrap() }}
        macro_rules! point {() => { v([next!(), next!(), next!()]) }}
        let (id, k) = (next!() as usize, next!() as u8);
        let (x, y, z) = (next!(), next!(), next!());
        let (o, d, reach, p, r, t) = (point!(), point!(), next!(), point!(), next!(), point!());
        let tol = 1e-7;
        let form = match k {
            0 => make_box([0.; 3], [x, y, z]),
            1 => make_cylinder([0.; 3], x, z),
            2 => make_cone([0.; 3], x, y, z),
            _ => {
                let ring = |a: &[(f64, f64)]| {
                    let pts = a.iter().map(|&(u, w)| Vec2 { x: u * x, y: w * y }).collect::<Vec<_>>();
                    Loop2::polygon(&pts)
                };
                let outer = ring(&[(0., 0.), (1., 0.), (1., 0.5), (0.6, 0.5), (0.6, 1.), (0., 1.)]);
                let hole = ring(&[(0.1, 0.1), (0.1, 0.4), (0.4, 0.4), (0.4, 0.1)]);
                extrude_planar_regions(&Plane::XY, &[Region2 { outer, holes: vec![hole] }], 0., z)
            }
        };

        let body = form.unwrap();
        let (record, order) = body.to_record().unwrap();
        let start = Instant::now();
        let q = Query::new(&record);
        let setup = start.elapsed().as_nanos();
        let mut row = Vec::<f64>::new();

        let hits = |q: &Query| q.ray(o, d, tol, reach);
        let start = Instant::now();
        if timing {
            for _ in 1..64 {
                std::hint::black_box(hits(&q)).ok();
            }
        }
        let h = hits(&q);
        let duration = start.elapsed().as_nanos();
        let (known, unknown) = q.ray_known(o, d, tol, reach);
        assert_eq!(unknown.is_none(), h.is_ok());
        if let Ok(complete) = h {
            assert_eq!(complete, known);
        }
        row.extend([unknown.is_some() as u8 as f64, known.len() as f64]);
        for (s, _, a) in known {
            row.push(s);
            row.extend(xyz(a));
        }

        let (best, missing) = q.closest_in_ball_known(p, r, tol);
        row.push(missing.len() as f64);
        row.extend(best.map_or([-1., 0., 0., 0.], |(s, _, a)| [s, a.x, a.y, a.z]));

        let faces = q.faces_at(t, tol);
        row.push(faces.len() as f64);
        let f = faces.first().map(|x| x.1);
        let uv = f.and_then(|i| q.face_uv(i, t, tol));
        let value = f.zip(uv);
        row.extend(value.and_then(|(i, uv)| q.face_point(i, uv)).map(xyz).unwrap_or_default());
        row.extend(value.and_then(|(i, uv)| q.face_normal(i, uv)).map(xyz).unwrap_or_default());
        row.push(f.is_some_and(|i| q.face_contains(i, t, tol)) as u8 as f64);
        row.push(q.faces_against(v([1., 0., 0.]), &[(t, v([0., 1., 0.]))], tol).len() as f64);

        let (material, normal, on, probe) = body.probe(&order, "query_trial", |b| {
            let material = b.classifier().material_at(xyz(p), tol);
            let normal = f.and_then(|i| b.outward_normal(i, xyz(t)));
            let on = f.is_some_and(|i| b.lies_on_face(i, xyz(t), tol));
            let probe = b.ray_hits(xyz(o), xyz(d));
            (material, normal, on, probe)
        }).unwrap();
        row.push(material.map_or(-1., |m| m as u8 as f64));
        row.push(on as u8 as f64);
        let n = v(normal.unwrap_or_default());
        let len = dist(n, v([0.; 3]));
        row.extend(xyz(n).map(|a| if len > 0. { a / len } else { 0. }));
        if let Some(h) = probe {
            let mut distances = h.iter().map(|hit| hit.distance).filter(|s| *s > tol && *s <= reach).collect::<Vec<_>>();
            distances.sort_by(f64::total_cmp);
            row.push(distances.len() as f64);
            row.extend(distances);
        } else {
            row.push(-1.);
        }

        if k == 0 || k == 3 {
            let sharp = q.sharp_convex_edges(0.6, tol);
            row.push(sharp.len() as f64);
            row.push(q.point_near_edges(&sharp, p, r) as u8 as f64);

            // Identify the same straight edge without assuming matching edge IDs.
            let marker = v([0.5 * x, 0., 0.]);
            let (e, [a, b]) = (0..q.record().edges.len())
                .filter_map(|e| Some((e, q.edge_interval(e)?)))
                .find(|(e, [a, b])| q.edge_at(*e, (a + b) / 2.).is_some_and(|(pos, _)| dist(pos, marker) < tol)).unwrap();
            let (center, dir) = q.edge_at(e, (a + b) / 2.).unwrap();
            row.extend(xyz(center));
            row.push(dist(dir, v([0.; 3])) * (b-a).abs());
            row.push(q.edge_faces(e).len() as f64);
            let samples = q.edge_points(e, 1e-3).unwrap();
            row.push(samples.len() as f64);
            row.push(dist(samples[0].1, samples.last().unwrap().1));
            row.push(q.edge_distance(e, p, 1e-3).unwrap());
        }

        // The records can swap U and V. Compare physical area and occupied fraction.
        let metrics = f.and_then(|i| body.with_trimmed_face(&order, i, |face| {
            let [[a, b], [c, e]] = face.uv_bounds();
            let u = a + (b-a) * 0.25;
            let mid = face.sample([u, (c + e) * 0.5])?;
            let ranges = face.v_spans(u)?;
            let mut width = 0.;
            for &[lo, hi] in &ranges {
                let first = face.sample([u, lo])?;
                let last = face.sample([u, hi])?;
                width += dist(v(first.point), v(last.point));
            }
            let boundary = face.boundary_samples(5)?;
            let all = !boundary.is_empty() && boundary.iter().all(|&uv| {
                face.sample(uv).is_some_and(|s| (s.point[2]-z).abs() < tol)
            });
            let full = dist(v(face.sample([u, c])?.point), v(face.sample([u, e])?.point));
            Some([
                (b-a) * (e-c) * mid.jacobian, mid.normal[2], mid.point[2],
                ranges.len() as f64, width / full, all as u8 as f64
            ])
        }).ok().flatten().flatten());
        row.extend(metrics.unwrap_or([-1.; 6]));

        write!(out, "{id} {} {}", if timing { setup } else { 0 }, if timing { duration } else { 0 }).unwrap();
        for x in row {
            write!(out, " {x}").unwrap();
        }
        writeln!(out).unwrap();
    }
}
