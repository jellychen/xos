//! Standalone adapter for SolidCraft at 2e34587e. Reads one box and five picks per line.
use solidcore_record::Vec3;
use solidcraft_kernel_solidcore::{
    Body, box_solid,
    surfaces::{patch_edges, patch_edges_on_face, remove_faces},
};
use std::io::{self, BufRead};

/// Returns the endpoint key for a finite model vertex in world coordinates.
fn vertex(body: &Body, index: u32) -> [f64; 3] {
    let p = body.vertex_point(index as usize).unwrap();
    [p.x, p.y, p.z]
}

/// Reports shape independently of the two kernels' unrelated source numbering.
fn emit(body: &Body) {
    let record = body.record();
    let mut segments = Vec::with_capacity(record.edges.len());
    for edge in &record.edges {
        let mut pair = edge.vertices.map(|i| vertex(body, i));
        pair.sort_by(|a, b| a.partial_cmp(b).unwrap());
        segments.push(pair);
    }
    segments.sort_by(|a, b| a.partial_cmp(b).unwrap());
    print!(
        "{} {} {} ",
        record.faces.len(),
        record.edges.len(),
        record.vertices.len()
    );
    for pair in segments {
        for point in pair {
            for x in point {
                print!("{x} ");
            }
        }
    }
    print!("{} ", body.face_area(0).unwrap().unwrap());
}

/// Exercises the actual adapter entry points including negative and tolerance probes.
fn main() {
    for row in io::stdin().lock().lines() {
        let values = row
            .unwrap()
            .split_whitespace()
            .map(|s| s.parse::<f64>().unwrap())
            .collect::<Vec<_>>();
        let points = values
            .chunks_exact(3)
            .map(|p| Vec3::new(p[0], p[1], p[2]))
            .collect::<Vec<_>>();
        assert_eq!(points.len(), 8);
        let body = box_solid(points[0], points[1]).unwrap();
        let face = body.face_at_point(points[2]).unwrap().unwrap();
        let sheet = remove_faces(&body, &[face]).unwrap();
        let at = &points[3..];
        emit(&patch_edges(&body, at).unwrap());
        emit(&patch_edges(&sheet, at).unwrap());
        emit(&patch_edges_on_face(&sheet, at, &body, face, 1e-8_f64).unwrap());
        let mut near = at.to_vec();
        let delta = points[2] - (points[0] + points[1]) * 0.5;
        let axis =
            delta * (1.0 / (delta.x * delta.x + delta.y * delta.y + delta.z * delta.z).sqrt());
        near[0] = near[0] + axis * 1e-5_f64;
        let cap = |p: &[Vec3], t| patch_edges_on_face(&sheet, p, &body, face, t).is_ok();
        for ok in [
            patch_edges(&body, &at[..3]).is_ok(),
            cap(&at[..3], 1e-8_f64),
            cap(&near, 1e-6_f64),
            cap(&near, 1e-4_f64),
            cap(at, 1e-10_f64),
            cap(at, 1.01),
        ] {
            print!("{} ", u8::from(ok));
        }
        println!();
    }
}
