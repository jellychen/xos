//! Compare native primitives, linear sweeps, STEP boundaries and mass properties in SolidCore.

#[path = "wall-reference.rs"]
mod wall_reference;

#[path = "query-reference.rs"]
mod query_reference;

#[path = "develop-reference.rs"]
mod develop_reference;

#[path = "affine-reference.rs"]
mod affine_reference;

#[path = "sketch-reference.rs"]
mod sketch_reference;

#[path = "analytic-reference.rs"]
mod analytic_reference;

#[path = "joint-reference.rs"]
mod joint_reference;
#[path = "rim-reference.rs"]
mod rim_reference;

#[path = "section-reference.rs"]
mod section_reference;

#[path = "curve-reference.rs"]
mod curve_reference;

#[path = "datum-reference.rs"]
mod datum_reference;

#[path = "motion-reference.rs"]
mod motion_reference;

#[path = "point-reference.rs"]
mod point_reference;

use solidcore_kernel::eval::{CurveEval, Frame, SurfaceEval};
use solidcore_ops::pcurve::{TrimFace, Trims};
use solidcore_record::brep::Curve2;

// This test-only implementation is compiled from the pinned upstream regression.
include!(env!("TS_TEST_FITTER"));
use solidcore_kernel::geom::vector3d::Vec3;
use solidcore_kernel::kernel::Kernel;
use solidcore_kernel::mass::integrator::properties::brep_mass_properties_default;
use solidcore_kernel::math::Vec2;
use solidcore_kernel::topology::brep::{edges, faces, is_manifold_solid, p1::vertices};
use solidcore_sweep::prism::extrude::extrude_region;
use solidcore_sweep::prism::profile::{Loop2, Region2, Seg2};
use solidcore_step::{p21, topology};
use solidcore_step_export::{brep_to_model, write, write_faceted};
use std::io::{self, BufRead, Read, Write};
use std::path::Path;

/// Read frames from a separate process, reconstruct actual kernel bodies and measure them.
fn inspect(path: &Path, report: Option<&std::ffi::OsString>) {
    let mut gaps = report.map(|p| std::io::BufWriter::new(std::fs::File::create_new(p).unwrap()));
    let mut source = std::io::BufReader::new(std::fs::File::open(path).unwrap());
    let mut id = 0;
    let mut elapsed = std::time::Duration::ZERO;
    while !source.fill_buf().unwrap().is_empty() {
        let mut length = [0; 4];
        source.read_exact(&mut length).unwrap();
        let size = u32::from_le_bytes(length) as usize;
        assert!(size > 0 && size <= (64 << 20));
        let mut raw = vec![0; size];
        source.read_exact(&mut raw).unwrap();
        let start = std::time::Instant::now();
        let data = p21::parse(std::str::from_utf8(&raw).unwrap()).unwrap();
        assert!(data.duplicates.is_empty());
        let result = topology::read_solids(&data);
        assert!(result.failures.is_empty(), "{id}: {:?}", result.failures);
        assert_eq!(result.solids.len(), 1, "{id}");
        let solid = &result.solids[0];
        assert!(!solid.sheet && solid.turned.is_empty(), "{id}: {:?}", solid.notes);
        let record = &solid.brep;
        let (body, _) = solidcore_ops::Body::from_record(record, false).unwrap();
        assert!(body.is_manifold_solid().unwrap());
        let m = body.mass_properties(1e-9).unwrap();
        elapsed += start.elapsed();
        if let Some(out) = &mut gaps {
            solidcore_ops::record_check::agreement(record).unwrap();
            let gap = solidcore_ops::record_check::largest_gap(record).unwrap().unwrap();
            writeln!(out, "{id} {}", gap.gap).unwrap();
        }
        println!(
            "{id} {} {} {} {} {} {} {} {}",
            record.vertices.len(), record.edges.len(), record.faces.len(),
            m.area, m.volume, m.centroid[0], m.centroid[1], m.centroid[2],
        );
        id += 1;
    }
    if let Some(out) = &mut gaps {
        out.flush().unwrap();
    }
    assert!(id > 0);
    eprintln!("read_ns {}", elapsed.as_nanos());
}

/// Count bodies, sheets and rejected roots in complete upstream regression files.
fn corpus(path: &Path, fitted: bool) {
    let text = std::fs::read_to_string(path).unwrap();
    let data = p21::parse(&text).unwrap();
    let result = if fitted {
        topology::read_solids_with(&data, &Fitted)
    } else {
        topology::read_solids(&data)
    };
    let sheets = result.solids.iter().filter(|solid| solid.sheet).count();
    println!("{} {} {}", result.solids.len() - sheets, sheets, result.failures.len());
}

/// Rebuild the complete document, reporting exact incidence and kernel measurements per root.
fn measure_step(path: &Path) {
    let text = std::fs::read_to_string(path).unwrap();
    let data = p21::parse(&text).unwrap();
    assert!(data.duplicates.is_empty());
    let result = topology::read_solids(&data);
    assert!(result.failures.is_empty(), "{:?}", result.failures);
    for solid in result.solids {
        let record = &solid.brep;
        let (body, _) = solidcore_ops::Body::from_record(record, false).unwrap();
        let (lo, hi) = body.bounds().unwrap();
        let (kind, area, volume) = if solid.sheet {
            assert!(!body.is_manifold_solid().unwrap());
            ("sheet", body.area(1e-9).unwrap(), 0.)
        } else {
            assert!(body.is_manifold_solid().unwrap());
            let m = body.mass_properties(1e-9).unwrap();
            ("body", m.area, m.volume)
        };
        println!("{kind} {} {} {} {area} {volume} {} {} {} {} {} {}",
                 record.vertices.len(), record.edges.len(), record.faces.len(),
                 lo[0], lo[1], lo[2], hi[0], hi[1], hi[2]);
    }
}

/// Inspect the exact input pcurves without changing any kernel tolerance or handling failures.
fn patch_record(path: &Path, fitted: bool) {
    let text = std::fs::read_to_string(path).unwrap();
    let data = p21::parse(&text).unwrap();
    assert!(data.duplicates.is_empty());
    let result = if fitted {
        topology::read_solids_with(&data, &Fitted)
    } else {
        topology::read_solids(&data)
    };
    assert_eq!(result.solids.len(), 1);
    assert!(result.failures.is_empty());
    let record = &result.solids[0].brep;
    let (body, order) = solidcore_ops::Body::from_record(record, false).unwrap();
    assert!(body.is_manifold_solid().unwrap());
    if fitted {
        solidcore_ops::record_check::validate(record).unwrap();
        let report = body.check(solidcore_ops::check::CheckLevel::All).unwrap();
        assert!(report.is_valid(), "{report}");
    }
    let areas: Vec<_> = (0..record.faces.len())
        .map(|face| body.face_area(&order, face, 1e-11).unwrap())
        .collect();
    let mass = body.mass_properties(1e-9).unwrap();
    let bounds = body.bounds().unwrap();
    let gap = solidcore_ops::record_check::largest_gap(record).unwrap().unwrap();
    let prepared = body.to_record().unwrap().0;
    let checked = solidcore_ops::record_check::largest_gap(&prepared).unwrap().unwrap();
    let query = solidcore_ops::query::Query::new(record);
    let walls: Vec<_> = (0..record.faces.len())
        .map(|face| {
            let angle = query.cylinder_angle_in_v(face);
            let extent = query.cylinder_axial_extent(face, 1e-9);
            let pick = query.cylinder_face(face, 1e-9);
            assert!(query.cylinder_axial_extent(face, 0.0).is_none());
            match (angle, extent, pick) {
                (Some(v), Some(interval), Some((origin, axis, radius, range, inward))) => {
                    assert!(interval.within_tolerance && interval.range == range);
                    Some(serde_json::json!({
                        "origin": origin, "axis": axis, "radius": radius, "range": range,
                        "inward": inward, "angle_in_v": v
                    }))
                }
                (None, None, None) => None,
                _ => panic!("Inconsistent cylinder query for face {face}"),
            }
        })
        .collect();
    println!("{}", serde_json::json!({
        "record": record, "prepared": prepared, "prepared_gap": checked.gap, "face_areas": areas,
        "area": mass.area, "volume": mass.volume, "centroid": mass.centroid,
        "inertia": mass.inertia_tensor(), "cylinders": walls,
        "gap": gap.gap, "bounds": bounds
    }));
}

/// Time one complete in-memory import, manifold query and mass estimate per repetition.
fn patch_time(path: &Path, n: usize, fitted: bool) {
    let text = std::fs::read_to_string(path).unwrap();
    let once = || {
        let data = p21::parse(&text).unwrap();
        assert!(data.duplicates.is_empty());
        let result = if fitted {
            topology::read_solids_with(&data, &Fitted)
        } else {
            topology::read_solids(&data)
        };
        assert!(result.failures.is_empty() && result.solids.len() == 1);
        let (body, _) = solidcore_ops::Body::from_record(&result.solids[0].brep, false).unwrap();
        assert!(body.is_manifold_solid().unwrap());
        let m = body.mass_properties(1e-9).unwrap();
        let inertia: f64 = m.inertia_tensor().iter().flatten().sum();
        m.area + m.volume + m.centroid[0] + m.centroid[1] + m.centroid[2] + inertia / m.volume
    };
    let check = once();
    let start = std::time::Instant::now();
    let sum: f64 = (0..n).map(|_| std::hint::black_box(once())).sum();
    let elapsed = start.elapsed().as_secs_f64();
    assert!((sum / n as f64 - check).abs() < 1e-8);
    println!("{} {}", 1e3 * elapsed / n as f64, check);
}

/// Export the actual kernel's periodic wall and its two full rims.
fn write_round_bodies(tapered: bool) {
    use solidcore_kernel::primitive::api_primitives::{create_cone, create_cylinder};
    let mut kernel = Kernel::default();
    let mut out = io::BufWriter::new(io::stdout().lock());
    for line in io::stdin().lock().lines() {
        let line = line.unwrap();
        let mut input = line.split_whitespace();
        let mut number = || input.next().unwrap().parse::<f64>().unwrap();
        let origin = Vec3::new(number(), number(), number());
        let body = if tapered {
            create_cone(&mut kernel, origin, number(), number(), number())
        } else {
            create_cylinder(&mut kernel, origin, number(), number())
        }.unwrap();
        assert!(input.next().is_none() && is_manifold_solid(&body).unwrap());
        let text = write(&brep_to_model(&body).unwrap()).unwrap();
        out.write_all(&u32::try_from(text.len()).unwrap().to_le_bytes()).unwrap();
        out.write_all(text.as_bytes()).unwrap();
    }
    out.flush().unwrap();
}

/// Curved fixtures are independent of the C++ constructors and their control nets.
fn curved_meridian(name: &str) -> Vec<solidcore_ops::sweep::Curve> {
    use solidcore_ops::sweep::Curve::{Arc, Line, Nurbs};
    use std::f64::consts::{PI, TAU};

    let south = [0., 0., -2.];
    let north = [0., 0., 2.];
    let rim = [2., 0., 0.];
    match name {
        "ring" => vec![Arc {
            center: [4., 0., 0.],
            axis: [0., -1., 0.],
            reference: [1., 0., 0.],
            radius: 1.,
            start: 0.,
            end: TAU,
        }],
        "sphere" => vec![
            Arc {
                center: [0.; 3],
                axis: [0., -1., 0.],
                reference: [0., 0., -1.],
                radius: 2.,
                start: 0.,
                end: PI,
            },
            Line { start: north, end: south },
        ],
        "quadratic" => vec![
            Line { start: [0.; 3], end: rim },
            Nurbs {
                degree: 2,
                points: vec![[2., 0., 0., 1.], [2., 0., 2., 1.], [0., 0., 2., 1.]],
                knots: vec![0., 0., 0., 1., 1., 1.],
            },
            Line { start: north, end: [0.; 3] },
        ],
        _ => panic!("unknown meridian"),
    }
}

/// Decode spatial profiles without sharing the C++ spline or circle representation.
fn rails(input: &mut std::str::SplitWhitespace<'_>, count: usize) -> Vec<solidcore_ops::sweep::Curve> {
    use solidcore_ops::sweep::Curve::{Arc, Line, Nurbs};
    let mut result = Vec::with_capacity(count);
    for _ in 0..count {
        let kind = input.next().unwrap();
        let mut number = || input.next().unwrap().parse::<f64>().unwrap();
        result.push(match kind {
            "L" => Line {
                start: [number(), number(), number()],
                end: [number(), number(), number()],
            },
            "A" => Arc {
                center: [number(), number(), number()],
                axis: [number(), number(), number()],
                reference: [number(), number(), number()],
                radius: number(),
                start: 0.,
                end: number(),
            },
            "N" => {
                let degree = number() as usize;
                let n = number() as usize;
                Nurbs {
                    degree,
                    points: (0..n).map(|_| [number(), number(), number(), number()]).collect(),
                    knots: (0..=n + degree).map(|_| number()).collect(),
                }
            }
            _ => panic!("unknown profile segment"),
        });
    }
    result
}

/// Exercise capped lofts and sweeps with native SolidCore curves.
fn sweep_trial(label: &str) {
    let linear = label == "extrude";
    let loft = label == "loft";
    let sweep = label == "path";
    let mut construction = std::time::Duration::ZERO;
    let mut elapsed = std::time::Duration::ZERO;
    for line in io::stdin().lock().lines() {
        let line = line.unwrap();
        let mut input = line.split_whitespace();
        let id = input.next().unwrap().parse::<usize>().unwrap();
        let count = input.next().unwrap().parse::<usize>().unwrap();
        let mut number = || input.next().unwrap().parse::<f64>().unwrap();
        let direction = if linear || loft { [number(), number(), number()] } else { [0., 0., 1.] };
        let travel = number();
        let draft = if linear || loft || sweep { number() } else { 0. };
        let mut sections = Vec::new();
        let mut params = Vec::new();
        let mut path = Vec::new();
        let mut maps = Vec::new();
        let profile = if sweep {
            let profile = rails(&mut input, count);
            if draft == 2. {
                let mut point = || std::array::from_fn(|_| input.next().unwrap().parse::<f64>().unwrap());
                for _ in 0..travel as usize {
                    maps.push(solidcore_ops::sweep::Affine {
                        m: [point(), point(), point()],
                        t: point(),
                    });
                }
            } else {
                path = rails(&mut input, travel as usize);
            }
            profile
        } else if loft {
            for _ in 0..count {
                let size = input.next().unwrap().parse().unwrap();
                sections.push(rails(&mut input, size));
            }
            if draft == 2. {
                params = (0..=count).map(|_| input.next().unwrap().parse::<f64>().unwrap()).collect();
            }
            Vec::new()
        } else if linear {
            rails(&mut input, count)
        } else if count == 0 {
            curved_meridian(input.next().unwrap())
        } else {
            let points: Vec<_> = (0..count).map(|_| [number(), 0., number()]).collect();
            (0..count)
                .map(|i| solidcore_ops::sweep::Curve::Line {
                    start: points[i],
                    end: points[(i + 1) % count],
                })
                .collect()
        };
        assert!(input.next().is_none());
        let start = std::time::Instant::now();
        let built = if sweep {
            use solidcore_ops::sweep::{sweep_placed, sweep_stations, Ends, SweepFrame};
            if draft == 2. {
                sweep_stations(&profile, &maps, Ends::Capped)
            } else {
                let frame = if draft == 0. { SweepFrame::Follow } else { SweepFrame::Translate };
                sweep_placed(&profile, &path, frame, true).map(|(body, _, _)| body)
            }
        } else if loft {
            use solidcore_ops::sweep::{loft_with, loft_to_point, loft_to_point_tangent, LoftOptions};
            if draft == 2. {
                solidcore_ops::sweep::loft_to_point_through(&sections, direction, &params)
            } else if count == 1 {
                if draft == 1. {
                    loft_to_point_tangent(&sections[0], direction)
                } else {
                    loft_to_point(&sections[0], direction)
                }
            } else {
                let opts = LoftOptions { align_circle_seams: draft == 0. };
                loft_with(&sections, travel as u32, true, opts)
            }
        } else if linear {
            solidcore_ops::sweep::extrude(
                &profile, direction, travel, draft, solidcore_ops::sweep::DraftCorner::Curvature, true,
            )
        } else {
            solidcore_ops::sweep::revolve(&profile, [0.; 3], direction, travel, true)
        };
        if (linear || loft || sweep) && id > 0 {
            construction += start.elapsed();
        }
        let Ok(body) = built else {
            println!("{id} failed");
            continue;
        };
        if !matches!(body.is_manifold_solid(), Ok(true)) {
            println!("{id} nonmanifold");
            continue;
        }
        let Ok(m) = body.mass_properties(1e-9) else {
            println!("{id} mass");
            continue;
        };
        let tensor = m.inertia_tensor();
        if id > 0 {
            elapsed += start.elapsed();
        }
        let [faces, edges, vertices] = body.counts().unwrap();
        print!(
            "{id} {vertices} {edges} {faces} {} {} {} {} {}",
            m.area, m.volume, m.centroid[0], m.centroid[1], m.centroid[2],
        );
        for component in tensor.iter().flatten() {
            print!(" {component}");
        }
        println!();
    }
    if linear || loft || sweep {
        eprintln!("construct_ns {}", construction.as_nanos());
    }
    eprintln!("{label}_ns {}", elapsed.as_nanos());
}

/// Build the same meridian loops in the upstream kernel and measure its native result.
fn helix_trial(exchange: bool) {
    use solidcore_ops::sweep::{screw_sweep_with, Curve, ScrewSweepOptions, ScrewWalls};
    solidcore_ops::session::set_thread_fixes(
        solidcore_kernel::kernel::UpstreamFixes::NAMES.iter().copied(),
    ).unwrap();
    let mut elapsed = std::time::Duration::ZERO;
    for row in io::stdin().lock().lines() {
        let row = row.unwrap();
        let mut fields = row.split_whitespace();
        let mut next = || fields.next().unwrap().parse::<f64>().unwrap();
        let (id, pitch, turns, tolerance) = (next() as usize, next(), next(), next());
        let walls = if next() == 0. { ScrewWalls::Pieces } else { ScrewWalls::Joined };
        let knots = (0..next() as usize).map(|_| (next(), next())).collect::<Vec<_>>();
        let law = (!knots.is_empty()).then_some(knots.as_slice());
        let options = ScrewSweepOptions { law, tolerance, walls };
        let loops = next() as usize;
        let mut profile = Vec::new();
        if loops == 0 {
            let center = [next(), 0., next()];
            let radius = next();
            for i in 0..4 {
                let start = i as f64 * std::f64::consts::FRAC_PI_2;
                profile.push(Curve::Arc { center, axis: [0.,1.,0.], reference: [1.,0.,0.],
                    radius, start, end: start + std::f64::consts::FRAC_PI_2 });
            }
        }
        for _ in 0..loops {
            let pts = (0..next() as usize).map(|_| [next(),0.,next()]).collect::<Vec<_>>();
            for i in 0..pts.len() {
                profile.push(Curve::Line { start: pts[i], end: pts[(i+1)%pts.len()] });
            }
        }
        let begin = std::time::Instant::now();
        let form = screw_sweep_with(&profile, [0.;3], [0.,0.,1.], pitch, turns, &options);
        if id > 0 {
            elapsed += begin.elapsed();
        }
        let Ok(body) = form else {
            println!("{id} refused");
            continue;
        };
        if !matches!(body.is_manifold_solid(), Ok(true)) {
            println!("{id} nonmanifold");
            continue;
        }
        let Ok(m) = body.mass_properties(1e-9) else {
            println!("{id} mass");
            continue;
        };
        if exchange {
            let record = body.to_record().unwrap().0;
            let (brep, _) = solidcore_convert::brep::to_kernel(
                &mut Kernel::default(), &record, false,
            ).unwrap();
            let bytes = write(&brep_to_model(&brep).unwrap()).unwrap();
            let mut output = io::stdout().lock();
            output.write_all(&u32::try_from(bytes.len()).unwrap().to_le_bytes()).unwrap();
            output.write_all(bytes.as_bytes()).unwrap();
            continue;
        }
        let [f,e,v] = body.counts().unwrap();
        println!("{id} {v} {e} {f} {} {} {} {} {}", m.area, m.volume, m.centroid[0], m.centroid[1], m.centroid[2]);
    }
    eprintln!("helix_ns {}", elapsed.as_nanos());
}

/// Measure the material after the upstream planar union and reflect the entire form.
fn material_trial() {
    use solidcore_ops::{prism::extrude_planar_regions, symmetry::mirror_symmetric};
    use solidcore_record::{Loop2, Plane, Region2, Vec2};
    solidcore_ops::session::set_thread_fixes(
        solidcore_kernel::kernel::UpstreamFixes::NAMES.iter().copied(),
    ).unwrap();
    let mut build = std::time::Duration::ZERO;
    let mut mirror = std::time::Duration::ZERO;
    for row in io::stdin().lock().lines() {
        let row = row.unwrap();
        let mut fields = row.split_whitespace();
        let mut next = || fields.next().unwrap().parse::<f64>().unwrap();
        let (id, start, end) = (next() as usize, next(), next());
        let origin = [next(), next(), next()];
        let normal = [next(), next(), next()];
        let mut regions = Vec::new();
        for _ in 0..next() as usize {
            let mut rings = Vec::new();
            for _ in 0..next() as usize {
                let pts = (0..next() as usize).map(|_| Vec2 { x: next(), y: next() })
                    .collect::<Vec<_>>();
                rings.push(Loop2::polygon(&pts));
            }
            regions.push(Region2 { outer: rings.remove(0), holes: rings });
        }
        let begin = std::time::Instant::now();
        let form = extrude_planar_regions(&Plane::XY, &regions, start, end);
        if id > 0 {
            build += begin.elapsed();
        }
        let Ok(body) = form else {
            println!("{id} refused");
            continue;
        };
        if !matches!(body.is_manifold_solid(), Ok(true)) {
            println!("{id} nonmanifold");
            continue;
        }
        let Ok(m) = body.mass_properties(1e-9) else {
            println!("{id} mass");
            continue;
        };
        let (record, _) = body.to_record().unwrap();
        let [f, e, v] = body.counts().unwrap();
        let begin = std::time::Instant::now();
        let same = mirror_symmetric(vec![body], origin, normal).map(i32::from).unwrap_or(-1);
        if id > 0 {
            mirror += begin.elapsed();
        }
        print!("{id} {v} {e} {f} {} {} {} {} {} {same}",
               m.area, m.volume, m.centroid[0], m.centroid[1], m.centroid[2]);
        for edge in &record.edges {
            let [a, b] = edge.vertices.map(|v| record.vertices[v as usize].point);
            if (a[2]-start).abs() < 1e-9 && (b[2]-start).abs() < 1e-9 {
                print!(" {} {} {} {}", a[0], a[1], b[0], b[1]);
            }
        }
        println!();
    }
    eprintln!("material_ns {}", build.as_nanos());
    eprintln!("mirror_ns {}", mirror.as_nanos());
}

/// Recover each source face by a point strictly inside its trimmed domain.
fn offset_trial() {
    use solidcore_ops::{
        draft, make_box, make_cylinder, offset::transform_face, offset_faces,
        query::Query, shell, sweep::{planar_faces, Curve}, thicken,
    };
    solidcore_ops::session::set_thread_fixes(
        solidcore_kernel::kernel::UpstreamFixes::NAMES.iter().copied(),
    ).unwrap();
    let mut elapsed = std::time::Duration::ZERO;
    for line in io::stdin().lock().lines() {
        let line = line.unwrap();
        let mut input = line.split_whitespace();
        let mut next = || input.next().unwrap().parse::<f64>().unwrap();
        let (id, kind) = (next() as usize, next() as usize);
        let (x, y, z) = (next(), next(), next());
        let (mask, d, angle) = (next() as usize, next(), next());
        let body = if kind >= 6 {
            make_cylinder([0.; 3], x, z)
        } else if kind == 4 || kind == 5 {
            let pts = [[0.; 3], [x, 0., 0.], [x, y, 0.], [0., y, 0.]];
            let curves = (0..4).map(|i| Curve::Line {
                start: pts[i], end: pts[(i+1)%4],
            }).collect::<Vec<_>>();
            planar_faces(&curves)
        } else {
            make_box([0.; 3], [x, y, z])
        }.unwrap();
        let (record, order) = body.to_record().unwrap();
        let query = Query::new(&record);
        let mut picks = Vec::new();
        let (u, v, w) = (x/2., y/2., z/2.);
        let mut centers = [[u,v,0.], [u,v,z], [u,0.,w], [x,v,w], [u,y,w], [0.,v,w]];
        if kind >= 6 {
            centers[..3].copy_from_slice(&[[0.; 3], [0.,0.,z], [0.,x,w]]);
        }
        for (f, [x, y, z]) in centers.into_iter().enumerate() {
            if mask & (1 << f) != 0 {
                let p = solidcore_record::Vec3 { x, y, z };
                let face = (0..record.faces.len()).find(|&j| {
                    query.face_uv(j, p, 1e-6).is_some()
                }).expect("face center");
                picks.push(face);
            }
        }
        let up = [0.,0.,1.];
        let start = std::time::Instant::now();
        let op = match kind {
            0 | 6 => offset_faces(&body, &order, &picks, d),
            1 | 7 => shell(&body, &order, &picks, d),
            2 => transform_face(&body, &order, picks[0], [d,0.,0.], [x,0.,0.],
                                [0.,1.,0.], angle).map(|_| ()),
            3 | 8 => draft(&body, &order, &picks, [0.;3], up, up, angle),
            _ => thicken(&body, d, kind == 5),
        };
        if id > 0 {
            elapsed += start.elapsed();
        }
        if op.is_err() {
            println!("{id} refused");
            continue;
        }
        if !matches!(body.is_manifold_solid(), Ok(true)) {
            println!("{id} nonmanifold");
            continue;
        }
        let Ok(m) = body.mass_properties(1e-9) else {
            println!("{id} mass");
            continue;
        };
        let [f, e, v] = body.counts().unwrap();
        println!("{id} {v} {e} {f} {} {} {} {} {}",
                 m.area, m.volume, m.centroid[0], m.centroid[1], m.centroid[2]);
    }
    eprintln!("offset_ns {}", elapsed.as_nanos());
}

/// Match physical edge midpoints, then use the record's order for every upstream edit.
fn blend_trial() {
    use solidcore_ops::{
        blend_ordered, chamfer_first_faces_ordered, chamfer_sides_ordered, make_box,
        make_cylinder, query::Query, Blend, BlendOptions, ChamferSecond, Corners,
    };
    solidcore_ops::session::set_thread_fixes(
        solidcore_kernel::kernel::UpstreamFixes::NAMES.iter().copied(),
    ).unwrap();
    let mut elapsed = std::time::Duration::ZERO;
    for line in io::stdin().lock().lines() {
        let line = line.unwrap();
        let mut input = line.split_whitespace();
        let mut next = || input.next().unwrap().parse::<f64>().unwrap();
        let (id, kind) = (next() as usize, next() as usize);
        let dims = [next(), next(), next()];
        let (d, other, n) = (next(), next(), next() as usize);
        let body = if kind == 6 || kind == 7 {
            make_cylinder([0.; 3], dims[0], dims[2])
        } else {
            make_box([0.; 3], dims)
        }.unwrap();
        let (record, order) = body.to_record().unwrap();
        let query = Query::new(&record);
        let mut picks = Vec::new();
        let mut sizes = Vec::new();
        for _ in 0..n {
            let p = solidcore_record::Vec3 { x: next(), y: next(), z: next() };
            let edge = (0..record.edges.len()).find(|&e| {
                query.edge_distance(e, p, 1e-6).is_some_and(|v| v < 2e-6)
            }).expect("edge midpoint");
            picks.push(edge);
            sizes.push(next());
        }
        let side = matches!(kind, 3 | 4 | 8 | 9);
        let mut faces = Vec::new();
        if side {
            let direction = if kind >= 8 { -1. } else { 1. };
            faces = chamfer_first_faces_ordered(&body, &order, &picks, [0.,0.,direction])
                .unwrap().into_iter().map(|(face,_)| face).collect();
        }
        let start = std::time::Instant::now();
        let op = if side {
            let second = if matches!(kind, 4 | 8) {
                ChamferSecond::Angle(other)
            } else {
                ChamferSecond::Distance(other)
            };
            chamfer_sides_ordered(&body, &order, &picks, &faces, d, second)
        } else {
            let law = match kind {
                0 | 6 => Blend::Chamfer,
                2 => Blend::Chord,
                _ => Blend::Round,
            };
            let radii = if kind == 5 { &sizes[..] } else { std::slice::from_ref(&d) };
            blend_ordered(&body, &order, law, &picks, radii, &[], Corners::Filled,
                          BlendOptions::default()).map(|_| ())
        };
        if id > 0 {
            elapsed += start.elapsed();
        }
        if op.is_err() {
            println!("{id} refused");
            continue;
        }
        if !matches!(body.is_manifold_solid(), Ok(true)) {
            println!("{id} nonmanifold");
            continue;
        }
        let Ok(m) = body.mass_properties(1e-9) else {
            println!("{id} mass");
            continue;
        };
        let [f, e, v] = body.counts().unwrap();
        println!("{id} {v} {e} {f} {} {} {} {} {}",
                 m.area, m.volume, m.centroid[0], m.centroid[1], m.centroid[2]);
    }
    eprintln!("blend_ns {}", elapsed.as_nanos());
}

/// Run an explicit SolidCore contract on independently built operands.
fn boolean_trial(proved: bool) {
    use solidcore_ops::{boolean::boolean_with, make_box, make_cone, make_cylinder, BooleanOp, Contract};
    solidcore_ops::session::set_thread_fixes(
        solidcore_kernel::kernel::UpstreamFixes::NAMES.iter().copied(),
    ).unwrap();
    let mut elapsed = std::time::Duration::ZERO;
    for line in io::stdin().lock().lines() {
        let line = line.unwrap();
        let mut input = line.split_whitespace();
        let mut number = || input.next().unwrap().parse::<f64>().unwrap();
        let id = number() as usize;
        let kind = number() as usize;
        let op = [BooleanOp::Union, BooleanOp::Subtract, BooleanOp::Intersect][number() as usize];
        let size = [number(), number(), number()];
        let p = [number(), number(), number()];
        let b = [number(), number(), number()];
        let (c, s) = (number(), number());
        let mut left = if kind == 7 {
            use solidcore_ops::sweep::{extrude, Curve, DraftCorner};
            let teeth = c as usize;
            let w = size[0]/(2*teeth-1) as f64;
            let mut points = vec![[0.; 3], [size[0],0.,0.]];
            for j in (0..teeth).rev() {
                let x = (2*j) as f64*w;
                if j+1 < teeth {
                    points.push([x+w,size[1]/3.,0.]);
                }
                points.push([if j+1 < teeth {x+w} else {size[0]}, size[1], 0.]);
                points.push([x, size[1], 0.]);
                if j > 0 {
                    points.push([x,size[1]/3.,0.]);
                }
            }
            let profile = (0..points.len()).map(|i| Curve::Line {
                start: points[i], end: points[(i+1)%points.len()],
            }).collect::<Vec<_>>();
            extrude(&profile, [0.,0.,1.], size[2], 0., DraftCorner::Curvature, true)
        } else if kind == 2 {
            make_cylinder([0.; 3], size[0], size[2])
        } else {
            make_box([0.; 3], size)
        }.unwrap();
        let mut right = match kind {
            0 | 7 => make_box(p, b).unwrap(),
            4..=6 => {
                let other = make_box([0.; 3], b).unwrap();
                let matrix = if kind == 6 {
                    [[c*c,c*s,s,0.],[-s,c,0.,0.],[-c*s,-s*s,c,0.],[p[0],p[1],p[2],1.]]
                } else if kind == 4 {
                    [[c,s,0.,0.],[-s,c,0.,0.],[0.,0.,1.,0.],[p[0],p[1],p[2],1.]]
                } else {
                    [[c,0.,s,0.],[0.,1.,0.,0.],[-s,0.,c,0.],[p[0],p[1],p[2],1.]]
                };
                other.transform(&matrix).unwrap();
                other
            }
            _ if b[0] == b[1] => make_cylinder(p, b[0], b[2]).unwrap(),
            _ => make_cone(p, b[0], b[1], b[2]).unwrap(),
        };
        if kind == 3 {
            std::mem::swap(&mut left, &mut right);
        }
        let start = std::time::Instant::now();
        let contract = if proved { Contract::Proved } else { Contract::Closed };
        let result = boolean_with(left, right, op, contract);
        if id > 0 {
            elapsed += start.elapsed();
        }
        match result {
            Err(_) => println!("{id} refused"),
            Ok(None) => println!("{id} empty"),
            Ok(Some(body)) => {
                if !matches!(body.is_manifold_solid(), Ok(true)) {
                    println!("{id} nonmanifold");
                    continue;
                }
                let Ok(m) = body.mass_properties(1e-9) else {
                    println!("{id} mass");
                    continue;
                };
                let [f, e, v] = body.counts().unwrap();
                let (record, _) = body.to_record().unwrap();
                println!("{id} {} {v} {e} {f} {} {} {} {} {}", record.shells.len(),
                    m.area, m.volume, m.centroid[0], m.centroid[1], m.centroid[2]);
            }
        }
    }
    eprintln!("boolean_ns {}", elapsed.as_nanos());
}

/// Imprint a complete sheet across a comb and retain the pieces containing the probes.
fn trim_trial() {
    use solidcore_ops::sweep::{planar_faces, Curve};
    let ring = |points: &[[f64; 3]]| {
        (0..points.len()).map(|i| Curve::Line {
            start: points[i], end: points[(i+1)%points.len()],
        }).collect::<Vec<_>>()
    };
    solidcore_ops::session::set_thread_fixes(
        solidcore_kernel::kernel::UpstreamFixes::NAMES.iter().copied(),
    ).unwrap();
    for row in io::stdin().lock().lines() {
        let row = row.unwrap();
        let mut fields = row.split_whitespace();
        let mut number = || fields.next().unwrap().parse::<f64>().unwrap();
        let id = number() as usize;
        let y = number();
        let _side = number();
        let picks = (0..number() as usize).map(|_| [number(), number(), 0.]).collect::<Vec<_>>();
        let mut curves = Vec::new();
        for _ in 0..number() as usize {
            let points = (0..number() as usize).map(|_| [number(), number(), 0.]).collect::<Vec<_>>();
            curves.extend(ring(&points));
        }
        let target = planar_faces(&curves).unwrap();
        let tool = planar_faces(&ring(&[
            [-4., y, -2.], [80., y, -2.], [80., y, 2.], [-4., y, 2.],
        ])).unwrap();
        let Ok(body) = solidcore_ops::trim::trim_sheet(&target, &tool, &picks) else {
            println!("{id} failed");
            continue;
        };
        let (record, order) = body.to_record().unwrap();
        let [faces, edges, vertices] = body.counts().unwrap();
        print!("{id} {} {faces} {edges} {vertices}", record.shells.len());
        for i in 0..faces {
            let m = body.face_centroid(&order, i, 1e-9).unwrap();
            print!(" {} {} {}", m.area, m.centroid[0], m.centroid[1]);
        }
        println!();
    }
}

/// Cut identical boxes and circular solids. Keep record setup outside the operation timer.
fn split_trial() {
    use solidcore_ops::split::{split_body, split_faces, Tool};
    use solidcore_record::brep::Surface;
    solidcore_ops::session::set_thread_fixes(
        solidcore_kernel::kernel::UpstreamFixes::NAMES.iter().copied(),
    ).unwrap();
    let mut elapsed = std::time::Duration::ZERO;
    for row in io::stdin().lock().lines() {
        let row = row.unwrap();
        let mut fields = row.split_whitespace();
        let id = fields.next().unwrap().parse::<usize>().unwrap();
        let kind = fields.next().unwrap().parse::<usize>().unwrap();
        let mut point = || std::array::from_fn(|_| fields.next().unwrap().parse::<f64>().unwrap());
        let size: [f64; 3] = point();
        let (origin, u_axis, v_axis) = (point(), point(), point());
        let tool = Tool {
            surface: Surface::Plane { origin, u_axis, v_axis },
            domain: [[-64., 64.]; 2],
        };
        assert!(fields.next().is_none());
        let source = if kind == 2 {
            solidcore_ops::make_cylinder([0.; 3], size[0], size[2])
        } else {
            solidcore_ops::make_box([0.; 3], size)
        }.unwrap();
        let mut result = Vec::new();
        let mut added = 0_usize;
        let mut duration = std::time::Duration::ZERO;
        if kind == 1 {
            let (_, order) = source.to_record().unwrap();
            let start = std::time::Instant::now();
            if let Ok(Some((body, counts))) =
                split_faces(&source, &order, &[0, 1, 2, 3, 4, 5], &[tool]) {
                duration = start.elapsed();
                added = counts.into_iter().sum();
                result.push(body);
            }
        } else if kind == 3 {
            use solidcore_ops::sweep::{planar_faces, Curve};
            let corners = [(-32., -32.), (32., -32.), (32., 32.), (-32., 32.)].map(|(u, v)| {
                std::array::from_fn(|j| origin[j] + u*u_axis[j] + v*v_axis[j])
            });
            let rim = (0..4).map(|i| Curve::Line {
                start: corners[i], end: corners[(i + 1) % 4],
            }).collect::<Vec<_>>();
            let sheet = planar_faces(&rim).unwrap();
            let (_, order) = sheet.to_record().unwrap();
            let start = std::time::Instant::now();
            if let Ok(Some((back, front))) =
                solidcore_ops::split::split_body_by_sheet(&source, &sheet, &order, 0) {
                duration = start.elapsed();
                result.extend([back, front]);
            }
        } else {
            let start = std::time::Instant::now();
            if let Ok(Some((back, front))) = split_body(&source, &tool) {
                duration = start.elapsed();
                result.extend([back, front]);
            }
        }
        if id > 0 {
            elapsed += duration;
        }
        print!("{id} {added}");
        for body in result {
            if !matches!(body.is_manifold_solid(), Ok(true)) {
                print!(" nonmanifold");
                break;
            }
            let Ok(m) = body.mass_properties(1e-9) else {
                print!(" mass");
                break;
            };
            let [faces, edges, vertices] = body.counts().unwrap();
            print!(" {vertices} {edges} {faces} {} {} {} {} {}",
                m.area, m.volume, m.centroid[0], m.centroid[1], m.centroid[2]);
        }
        println!();
    }
    eprintln!("split_ns {}", elapsed.as_nanos());
}

/// Build native +Z cylinders using the public primitive, without importing any STEP record.
fn cylinder_trial() {
    let mut elapsed = std::time::Duration::ZERO;
    for line in io::stdin().lock().lines() {
        let line = line.unwrap();
        let mut input = line.split_whitespace();
        let id = input.next().unwrap().parse::<usize>().unwrap();
        let mut number = || input.next().unwrap().parse::<f64>().unwrap();
        let origin = [number(), number(), number()];
        let (radius, height) = (number(), number());
        assert!(input.next().is_none());
        let start = std::time::Instant::now();
        let Ok(body) = solidcore_ops::make_cylinder(origin, radius, height) else {
            println!("{id} failed");
            continue;
        };
        assert!(body.is_manifold_solid().unwrap());
        let m = body.mass_properties(1e-9).unwrap();
        let tensor = m.inertia_tensor();
        if id > 0 {
            elapsed += start.elapsed();
        }
        let [faces, edges, vertices] = body.counts().unwrap();
        print!(
            "{id} {vertices} {edges} {faces} {} {} {} {} {}",
            m.area, m.volume, m.centroid[0], m.centroid[1], m.centroid[2],
        );
        for component in tensor.iter().flatten() {
            print!(" {component}");
        }
        println!();
    }
    eprintln!("cylinder_ns {}", elapsed.as_nanos());
}

/// Resolve actual SolidCore product structure separately from the definition-space bodies.
fn assembly(path: &Path, repetitions: usize) {
    let text = std::fs::read_to_string(path).unwrap();
    let once = |print_rows: bool| {
        let data = p21::parse(&text).unwrap();
        assert!(data.duplicates.is_empty());
        let structure = solidcore_record::step::product::read(&data).unwrap();
        let placed = solidcore_ops::placed_bodies(&structure).unwrap();
        let result = topology::read_solids(&data);
        assert!(result.failures.is_empty() && !placed.is_empty());
        let mut checksum = 0.;
        for (i, solid) in result.solids.iter().enumerate() {
            let (body, _) = solidcore_ops::Body::from_record(&solid.brep, false).unwrap();
            assert!(body.is_manifold_solid().unwrap());
            let m = body.mass_properties(1e-9).unwrap();
            let inertia = m.inertia_tensor();
            checksum += m.area + m.volume + m.centroid.iter().sum::<f64>()
                + inertia.iter().flatten().sum::<f64>() / m.volume;
            if print_rows {
                print!("body {i} {}", m.volume);
                for v in m.centroid.iter().chain(inertia.iter().flatten()) {
                    print!(" {v}");
                }
                println!();
            }
        }
        for use_ in &placed {
            checksum += use_.transform.iter().flatten().sum::<f64>();
            if print_rows {
                let index = result.solids.iter().position(|s| s.item == use_.entity).unwrap();
                print!("placed {index}");
                for v in use_.transform.iter().flatten() {
                    print!(" {v}");
                }
                println!();
            }
        }
        checksum
    };
    let check = once(repetitions == 0);
    if repetitions > 0 {
        let start = std::time::Instant::now();
        let sum: f64 = (0..repetitions).map(|_| std::hint::black_box(once(false))).sum();
        let elapsed = start.elapsed().as_secs_f64();
        assert!((sum / repetitions as f64 - check).abs() < 1e-6);
        println!("{} {}", 1e3 * elapsed / repetitions as f64, check);
    }
}

/// Compare whole-body rotation axes on the original face supports.
fn rotation_axis(path: &Path) {
    let text = std::fs::read_to_string(path).unwrap();
    let data = p21::parse(&text).unwrap();
    let result = topology::read_solids(&data);
    assert_eq!(result.solids.len(), 1);
    assert!(result.failures.is_empty());
    let record = &result.solids[0].brep;
    let (body, _) = solidcore_ops::Body::from_record(record, false).unwrap();
    assert!(body.is_manifold_solid().unwrap());
    let surfaces: Vec<_> = record.faces.iter()
        .map(|face| solidcore_convert::surface(&face.surface).unwrap())
        .collect();
    let axis = solidcore_sweep::sweep::swept_volume::revolution_axis(&surfaces);
    println!("{}", serde_json::to_string(&axis).unwrap());
}

/// Feed independent numeric frames through the original point generator.
fn rings() {
    for line in io::stdin().lock().lines() {
        let input = line.unwrap();
        let mut fields = input.split_whitespace();
        let mut value = || fields.next().unwrap().parse::<f64>().unwrap();
        let point = [value(), value(), value()];
        let axis = [value(), value(), value()];
        let points = solidcore_ops::axial_section::points_round_axis(
            point, axis, value(), value(), value() as usize,
        );
        println!("{}", serde_json::to_string(&points).unwrap());
    }
}

/// Compare the analytic inverse on an identical batch of world-space inputs.
fn project_round() {
    use solidcore_kernel::eval::Surface;
    use solidcore_kernel::math::Vec3 as Vector;
    let mut output = io::BufWriter::new(io::stdout().lock());
    let mut text = String::new();
    io::stdin().read_to_string(&mut text).unwrap();
    let mut fields = text.split_whitespace();
    while let Some(kind) = fields.next() {
        let count: usize = fields.next().unwrap().parse().unwrap();
        let mut vector = || std::array::from_fn(|_| fields.next().unwrap().parse::<f64>().unwrap());
        let frame = Frame { origin: vector(), x_axis: vector(), y_axis: vector() };
        let [r, b, height] = vector();
        let form = match kind {
            "0" => Surface::Cylinder { frame, radius: r },
            "1" => Surface::Cone { frame, radius_at_origin: r, half_angle: ((b-r)/height).atan() },
            "2" => Surface::Sphere { frame, radius: r },
            "3" => Surface::Torus { frame, major_radius: r, minor_radius: b, tube_start: 0. },
            _ => panic!("unknown support"),
        };
        let surface = SurfaceEval::new(&form).unwrap();
        let points: Vec<_> = (0..count).map(|_| {
            let [x, y, z] = vector();
            Vector::new(x, y, z)
        }).collect();
        let mut result = vec![None; count];
        let once = |out: &mut [Option<[f64; 2]>]| {
            for (entry, &p) in out.iter_mut().zip(&points) {
                *entry = surface.project(p, None, 1e-7);
            }
        };
        once(&mut result);
        let start = std::time::Instant::now();
        for _ in 0..8 {
            once(std::hint::black_box(&mut result));
        }
        writeln!(output, "{}", start.elapsed().as_nanos()).unwrap();
        for uv in result {
            let [u, v] = uv.unwrap();
            writeln!(output, "{u} {v}").unwrap();
        }
    }
}

/// Evaluate the original polynomial or rational pcurve and its first derivative.
fn uv_points() {
    let mut output = io::BufWriter::new(io::stdout().lock());
    for line in io::stdin().lock().lines() {
        let (curve, ts): (Curve2, Vec<f64>) = serde_json::from_str(&line.unwrap()).unwrap();
        let flux = solidcore_ops::pcurve::FluxPcurve::new(&curve);
        for t in ts {
            match (solidcore_ops::pcurve::eval(&curve, t), flux.eval_d1(t)) {
                (Some([u, v]), Some((_, [du, dv]))) => writeln!(output, "{u} {v} {du} {dv}").unwrap(),
                (None, None) => writeln!(output, "none").unwrap(),
                _ => panic!("inconsistent pcurve evaluation"),
            }
        }
    }
}

/// Reconstruct the shared STEP fixture once and time only the public signed line query.
fn tensor_lines(path: &Path) {
    solidcore_ops::session::set_thread_fixes(
        solidcore_kernel::kernel::UpstreamFixes::NAMES.iter().copied(),
    ).unwrap();
    let text = std::fs::read_to_string(path).unwrap();
    let data = p21::parse(&text).unwrap();
    let result = topology::read_solids(&data);
    assert_eq!(result.solids.len(), 1);
    assert!(result.failures.is_empty());
    let record = &result.solids[0].brep;
    let (body, order) = solidcore_ops::Body::from_record(record, false).unwrap();
    assert!(body.is_manifold_solid().unwrap());
    let roof = (0..record.faces.len()).find(|&face| {
        body.face_line_hits(&order, face, [2., 1.5, 4.], [0., 0., -1.])
            .is_ok_and(|hits| hits.iter().any(|hit| (hit.point[2] - 2.5).abs() < 1e-7))
    }).unwrap();
    let mut out = io::BufWriter::new(io::stdout().lock());
    for line in io::stdin().lock().lines() {
        let line = line.unwrap();
        let mut fields = line.split_whitespace();
        let id = fields.next().unwrap();
        let mut point = || std::array::from_fn(|_| fields.next().unwrap().parse::<f64>().unwrap());
        let (origin, direction) = (point(), point());
        let start = std::time::Instant::now();
        let result = body.face_line_hits(&order, roof, origin, direction);
        let duration = start.elapsed().as_nanos();
        match result {
            Ok(hits) => {
                write!(out, "{id} {duration} {}", hits.len()).unwrap();
                for h in hits {
                    write!(out, " {} {} {} {} {} {}", h.parameter, h.point[0], h.point[1],
                           h.point[2], h.uv[0], h.uv[1]).unwrap();
                }
                writeln!(out).unwrap();
            }
            Err(_) => writeln!(out, "{id} {duration} -1").unwrap(),
        }
    }
}

fn main() {
    let args: Vec<_> = std::env::args_os().collect();
    if args.len() == 3 && args[1] == "--line-trial" {
        return tensor_lines(Path::new(&args[2]));
    }
    if args.len() == 2 && args[1] == "--project-round" {
        return project_round();
    }
    if args.len() == 2 && args[1] == "--uv-points" {
        return uv_points();
    }
    if args.len() == 3 && args[1] == "--rotation-axis" {
        return rotation_axis(Path::new(&args[2]));
    }
    if args.len() == 2 && args[1] == "--rings" {
        return rings();
    }
    if args.len() == 3 && args[1] == "--placed-step" {
        return assembly(Path::new(&args[2]), 0);
    }
    if args.len() == 4 && args[1] == "--assembly-time" {
        return assembly(Path::new(&args[2]), args[3].to_str().unwrap().parse().unwrap());
    }
    if args.len() == 2 && args[1] == "--write-cylinders" {
        return write_round_bodies(false);
    }
    if args.len() == 2 && args[1] == "--write-frustums" {
        return write_round_bodies(true);
    }
    if args.len() == 2 && args[1] == "--revolve-trial" {
        return sweep_trial("revolve");
    }
    if args.len() == 2 && args[1] == "--extrude-trial" {
        return sweep_trial("extrude");
    }
    if args.len() == 2 && args[1] == "--loft-trial" {
        return sweep_trial("loft");
    }
    if args.len() == 2 && (args[1] == "--helix-trial" || args[1] == "--helix-step") {
        return helix_trial(args[1] == "--helix-step");
    }
    if args.len() == 2 && args[1] == "--material-trial" {
        return material_trial();
    }
    if args.len() == 2 && args[1] == "--offset-trial" {
        return offset_trial();
    }
    if args.len() == 2 && args[1] == "--blend-trial" {
        return blend_trial();
    }
    if args.len() == 2 && args[1] == "--boolean-trial" {
        return boolean_trial(true);
    }
    if args.len() == 2 && args[1] == "--boolean-closed" {
        return boolean_trial(false);
    }
    if args.len() == 2 && args[1] == "--trim-trial" {
        return trim_trial();
    }
    if args.len() == 2 && args[1] == "--split-trial" {
        return split_trial();
    }
    if args.len() == 2 && (args[1] == "--wall-trial" || args[1] == "--selection-trial") {
        return wall_reference::trial(args[1] == "--selection-trial");
    }
    if args.len() == 2 && (args[1] == "--query-trial" || args[1] == "--query-time") {
        return query_reference::trial(args[1] == "--query-time");
    }
    if args.len() == 2 && (args[1] == "--develop-trial" || args[1] == "--develop-time") {
        return develop_reference::trial(args[1] == "--develop-time");
    }
    if args.len() == 2 && (args[1] == "--affine-trial" || args[1] == "--affine-time") {
        return affine_reference::trial(args[1] == "--affine-time");
    }
    if args.len() == 2 && (args[1] == "--sketch-trial" || args[1] == "--sketch-time") {
        return sketch_reference::trial(args[1] == "--sketch-time");
    }
    if args.len() == 2 && args[1] == "--analytic-trial" {
        return analytic_reference::trial();
    }
    if args.len() == 2 && (args[1] == "--rim-trial" || args[1] == "--rim-time") {
        return rim_reference::trial(args[1] == "--rim-time");
    }
    if args.len() == 2 && (args[1] == "--joint-trial" || args[1] == "--joint-time") {
        return joint_reference::trial(args[1] == "--joint-time");
    }
    if args.len() == 2 && (args[1] == "--section-trial" || args[1] == "--section-time") {
        return section_reference::trial(args[1] == "--section-time");
    }
    if args.len() == 2 && args[1] == "--curve-trial" {
        return curve_reference::trial();
    }
    if args.len() == 2 && args[1] == "--datum-trial" {
        return datum_reference::trial();
    }
    if args.len() == 2 && args[1] == "--motion-trial" {
        return motion_reference::trial();
    }
    if args.len() == 2 && args[1] == "--point-trial" {
        return point_reference::trial();
    }
    if args.len() == 2 && args[1] == "--path-trial" {
        return sweep_trial("path");
    }
    if args.len() == 2 && args[1] == "--cylinder-trial" {
        return cylinder_trial();
    }
    if args.len() == 4 && (args[1] == "--patch-time" || args[1] == "--fitted-time") {
        return patch_time(Path::new(&args[2]), args[3].to_str().unwrap().parse().unwrap(), args[1] == "--fitted-time");
    }
    if args.len() == 3 && (args[1] == "--patch-record" || args[1] == "--fitted-record") {
        return patch_record(Path::new(&args[2]), args[1] == "--fitted-record");
    }
    if args.len() == 3 && args[1] == "--measure-step" {
        return measure_step(Path::new(&args[2]));
    }
    if args.len() == 3 && (args[1] == "--inspect-step" || args[1] == "--inspect-fitted") {
        return corpus(Path::new(&args[2]), args[1] == "--inspect-fitted");
    }
    if matches!(args.len(), 3 | 4) && args[1] == "--read-step" {
        return inspect(Path::new(&args[2]), args.get(3));
    }
    let mut export = match args.len() {
        1 => None,
        2 if args[1] == "--fill" => None,
        3 if args[1] == "--write-step" => {
            let file = std::fs::File::create_new(&args[2]).unwrap();
            Some(std::io::BufWriter::new(file))
        }
        _ => panic!("expected [--read-step | --write-step] <file>"),
    };
    let mut kernel = Kernel::default();
    let mut written = std::time::Duration::ZERO;
    let mut elapsed = std::time::Duration::ZERO;
    for line in io::stdin().lock().lines() {
        let line = line.unwrap();
        let mut input = line.split_whitespace();
        let id = input.next().unwrap();
        let mut number = || input.next().unwrap().parse::<f64>().unwrap();
        let height = number();
        let mut vector = || [number(), number(), number()];
        let frame = Frame {
            origin: vector(),
            x_axis: vector(),
            y_axis: vector(),
        };
        let holes = number() as usize;
        let mut loops = Vec::new();
        let mut ring = || {
            let count = number() as usize;
            let vertices: Vec<_> = (0..count).map(|_| Vec2::new(number(), number())).collect();
            if args.len() == 2 {
                loops.push(vertices.iter().map(|p| [p.x, p.y]).collect::<Vec<_>>());
            }
            Loop2 {
                segs: (0..count)
                    .map(|i| Seg2::Line {
                        a: vertices[i],
                        b: vertices[(i + 1) % count],
                    })
                    .collect(),
            }
        };
        let region = Region2 {
            outer: ring(),
            holes: (0..holes).map(|_| ring()).collect(),
        };
        assert!(input.next().is_none());
        let start = std::time::Instant::now();
        if args.len() == 2 {
            let (vertices, mut triangles) = solidcore_tess::triangulate_planar(&loops).unwrap();
            elapsed += start.elapsed();
            assert!(vertices.iter().eq(loops.iter().flatten()));
            for t in &mut triangles {
                let offset = (0..3).min_by_key(|i| t[*i]).unwrap();
                t.rotate_left(offset);
            }
            triangles.sort_unstable();
            let mut line = id.to_string();
            for [a,b,c] in triangles {
                line.push_str(&format!(" {a} {b} {c}"));
            }
            println!("{line}");
            continue;
        }
        let result = extrude_region(
            &mut kernel,
            &frame,
            &region,
            height.min(0.0),
            height.max(0.0),
        );
        elapsed += start.elapsed();
        let Ok(mut solid) = result else {
            println!("{id} sweep_error");
            continue;
        };
        if !is_manifold_solid(&solid).unwrap() {
            println!("{id} not_manifold");
            continue;
        }
        if let Some(out) = &mut export {
            let start = std::time::Instant::now();
            let model = brep_to_model(&solid).unwrap();
            let advanced = write(&model).unwrap();
            written += start.elapsed();
            for doc in [advanced, write_faceted(&model).unwrap()] {
                out.write_all(&u32::try_from(doc.len()).unwrap().to_le_bytes()).unwrap();
                out.write_all(doc.as_bytes()).unwrap();
            }
        }
        let mass = brep_mass_properties_default(
            &kernel, &mut solid, 1e-9, 1.0, Vec3::new(0.0, 0.0, 0.0),
        );
        let Ok(mass) = mass else {
            println!("{id} measure_error");
            continue;
        };
        println!(
            "{id} {} {} {} {} {} {} {} {}",
            vertices(&solid, None).unwrap().len(),
            edges(&solid, None).unwrap().len(),
            faces(&solid, None).unwrap().len(),
            mass.properties.area,
            mass.properties.volume,
            mass.centroid.x,
            mass.centroid.y,
            mass.centroid.z,
        );
    }
    if let Some(out) = &mut export {
        out.flush().unwrap();
        eprintln!("write_ns {}", written.as_nanos());
    }
    let op = if args.len() == 2 { "fill" } else { "sweep" };
    eprintln!("{op}_ns {}", elapsed.as_nanos());
}
