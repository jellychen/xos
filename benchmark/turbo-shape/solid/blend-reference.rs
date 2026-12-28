/// Match physical edge midpoints, then use the record's order for every upstream edit.
fn blend_trial() {
    use solidcore_ops::{
        blend_ordered, chamfer_first_faces_ordered, chamfer_sides_ordered, make_box, make_cylinder,
        query::Query, Blend, BlendOptions, ChamferSecond, Corners,
    };
    solidcore_ops::session::set_thread_fixes(
        solidcore_kernel::kernel::UpstreamFixes::NAMES
            .iter()
            .copied(),
    )
    .unwrap();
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
        }
        .unwrap();
        let (record, order) = body.to_record().unwrap();
        let query = Query::new(&record);
        let mut picks = Vec::new();
        let mut sizes = Vec::new();
        for _ in 0..n {
            let p = solidcore_record::Vec3 {
                x: next(),
                y: next(),
                z: next(),
            };
            let edge = (0..record.edges.len())
                .find(|&e| query.edge_distance(e, p, 1e-6).is_some_and(|v| v < 2e-6))
                .expect("edge midpoint");
            picks.push(edge);
            sizes.push(next());
        }
        let side = matches!(kind, 3 | 4 | 8 | 9);
        let mut faces = Vec::new();
        if side {
            let direction = if kind >= 8 { -1. } else { 1. };
            faces = chamfer_first_faces_ordered(&body, &order, &picks, [0., 0., direction])
                .unwrap()
                .into_iter()
                .map(|(face, _)| face)
                .collect();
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
            let radii = if kind == 5 {
                &sizes[..]
            } else {
                std::slice::from_ref(&d)
            };
            blend_ordered(
                &body,
                &order,
                law,
                &picks,
                radii,
                &[],
                Corners::Filled,
                BlendOptions::default(),
            )
            .map(|_| ())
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
        if std::env::args().nth(1).as_deref() == Some("--chains") {
            let (rec, order) = body.to_record().unwrap();
            print!("{id} {}", rec.edges.len());
            for e in &rec.edges {
                for vertex in e.vertices {
                    for x in rec.vertices[vertex as usize].point {
                        print!(" {x}");
                    }
                }
            }
            for i in 0..rec.edges.len() {
                let chain = solidcore_ops::tangent_chain_with(
                    &body,
                    Some(&order),
                    &[i],
                    &[],
                    solidcore_ops::ChainAngles::one(0.5_f64.to_radians()),
                )
                .unwrap();
                print!(" {}", chain.members.len());
                for id in chain.members {
                    print!(" {id}");
                }
            }
            println!();
            continue;
        }
        let Ok(m) = body.mass_properties(1e-9) else {
            println!("{id} mass");
            continue;
        };
        let [f, e, v] = body.counts().unwrap();
        println!(
            "{id} {v} {e} {f} {} {} {} {} {}",
            m.area, m.volume, m.centroid[0], m.centroid[1], m.centroid[2]
        );
    }
    eprintln!("blend_ns {}", elapsed.as_nanos());
}
