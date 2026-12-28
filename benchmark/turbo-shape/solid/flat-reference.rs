//! Replay the same indexed display mesh against the upstream straight chord refiner.
use solidcore_ops::{make_box, make_cone, make_cylinder};
use solidcore_record::{brep::Surface, Vec3};
use solidcore_tess::{subdivide_flat_edges, Mesh};
use std::io::{self, BufRead};

fn read_mesh(next: &mut impl FnMut() -> f64) -> Mesh {
    let vertices = next() as usize;
    let triangles = next() as usize;
    let mut mesh = Mesh::default();
    for _ in 0..vertices {
        mesh.positions.push(Vec3::new(next(), next(), next()));
        mesh.normals.push(Vec3::new(next(), next(), next()));
    }
    for _ in 0..triangles {
        mesh.triangles
            .push([next() as u32, next() as u32, next() as u32]);
        mesh.tri_face.push(next() as u32);
    }
    mesh
}

// Dyadic box coordinates permit exact geometric welding in the budget sweep.
fn unpaired(mesh: &Mesh) -> usize {
    use std::collections::HashSet;
    let mut edges = HashSet::new();
    let key = |i: u32| {
        let p = mesh.positions[i as usize];
        [p.x, p.y, p.z].map(|x| if x == 0.0 { 0 } else { x.to_bits() })
    };
    for &[a, b, c] in &mesh.triangles {
        for (u, v) in [(a, b), (b, c), (c, a)] {
            assert_ne!(key(u), key(v));
            assert!(edges.insert((key(u), key(v))));
        }
    }
    edges
        .iter()
        .filter(|&&(a, b)| !edges.contains(&(b, a)))
        .count()
}

fn main() {
    let mut budgets = 0;
    let mut open = 0;
    let mut different = 0;
    let mut vertices = 0;
    let mut triangles = 0;
    let mut count = 0;
    let mut error = 0.0_f64;
    for line in io::stdin().lock().lines() {
        let row = line.unwrap();
        let mut fields = row.split_whitespace();
        let mut next = || fields.next().unwrap().parse::<f64>().unwrap();
        let kind = next() as u8;
        let (a, b, h, length) = (next(), next(), next(), next());
        let limit = next() as usize;
        let input = read_mesh(&mut next);
        let actual = read_mesh(&mut next);
        assert!(fields.next().is_none());
        let body = match kind {
            0 => make_box([0.; 3], [a, b, h]),
            1 => make_cylinder([0.; 3], a, h),
            _ => make_cone([0.; 3], a, b, h),
        }
        .unwrap();
        let (mut record, _) = body.to_record().unwrap();
        if kind != 0 {
            // This operation reads only the geometry for each triangle's face number.
            // Both local half-turn charts refer to the same native wall support.
            let mut caps: Vec<_> = record
                .faces
                .iter()
                .filter(|f| {
                    matches!(
                        f.surface,
                        Surface::Plane { .. } | Surface::PlaneThrough { .. }
                    )
                })
                .cloned()
                .collect();
            assert_eq!(caps.len(), 2);
            let wall = record
                .faces
                .iter()
                .find(|f| matches!(f.surface, Surface::Cylinder { .. } | Surface::Cone { .. }))
                .unwrap();
            caps.extend([wall.clone(), wall.clone()]);
            record.faces = caps;
        }
        let expected = subdivide_flat_edges(&input, &record, length, limit).unwrap();
        if limit < 65536 {
            budgets += 1;
            assert_eq!(unpaired(&actual), 0);
            let missing = unpaired(&expected);
            println!(
                "budget {limit} {} {} {missing}",
                actual.positions.len(),
                expected.positions.len()
            );
            if missing > 0 {
                open += 1;
            }
            if actual.triangles != expected.triangles {
                different += 1;
            }
            continue;
        }
        assert_eq!(
            actual.positions.len(),
            expected.positions.len(),
            "case {count}"
        );
        assert!(
            actual.triangles == expected.triangles && actual.tri_face == expected.tri_face,
            "connectivity at {count}"
        );
        for (p, q) in actual.positions.iter().zip(&expected.positions) {
            for (a, b) in [(p.x, q.x), (p.y, q.y), (p.z, q.z)] {
                assert_eq!(
                    (a as f32).to_bits(),
                    (b as f32).to_bits(),
                    "position at {count}"
                );
            }
        }
        for (p, q) in actual.normals.iter().zip(&expected.normals) {
            for (a, b) in [(p.x, q.x), (p.y, q.y), (p.z, q.z)] {
                assert_eq!(
                    (a as f32).to_bits(),
                    (b as f32).to_bits(),
                    "normal at {count}"
                );
                error = error.max((a - b).abs());
            }
        }
        vertices += actual.positions.len();
        triangles += actual.triangles.len();
        count += 1;
    }
    assert_eq!(count, 192);
    assert_eq!(budgets, 80);
    println!("{count} {vertices} {triangles} {error} {budgets} {open} {different}");
}
