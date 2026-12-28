//! Exercises the pinned loopback serializer, record checker and native binary codec.

#![allow(dead_code)]
extern crate self as solidcraft_kernel_api;

use solidcore_record::brep::{Brep, envelope::Metadata};
use std::path::Path;

type Result<T, E = KernelError> = std::result::Result<T, E>;
type BackendError = KernelError;
const BREP_COORDINATE_CEILING: &str = "non-finite or excessive coordinate";

#[derive(Debug)]
enum KernelError {
    Invalid(String),
    Failed(String),
    CoordinateCeiling,
}

#[derive(Clone, Debug)]
struct Body {
    record: Brep,
    size: f64,
    color: Option<[f32; 3]>,
    paint: Option<()>,
    material: Option<()>,
    face_sources: Option<()>,
    splits: Option<()>,
    history: Option<()>,
    regularization_protected: bool,
    mesh: Option<()>,
}

impl Body {
    fn bare(record: Brep, _: Option<()>) -> Self {
        Self {
            record, size: 0., color: None, paint: None, material: None, face_sources: None,
            splits: None, history: None, regularization_protected: false, mesh: None,
        }
    }

    fn record(&self) -> &Brep {
        &self.record
    }

    fn face_count(&self) -> usize {
        self.record.faces.len()
    }

    fn edge_count(&self) -> usize {
        self.record.edges.len()
    }
}

fn hold(body: Body) -> Body {
    body
}

fn guard<T>(_: &str, call: impl FnOnce() -> Result<T>) -> Result<T> {
    call()
}

mod metadata {
    use super::*;

    pub fn encode(body: &Body) -> Result<Metadata> {
        assert!(body.paint.is_none() && body.splits.is_none() && body.face_sources.is_none());
        assert!(body.history.is_none() && body.material.is_none() && body.color.is_none());
        Ok(Metadata {
            version: 1, color: body.color, paint: None, boundaries: None, face_sources: None,
            history: None, preserve_boundaries: body.regularization_protected,
        })
    }

    pub fn apply(body: &mut Body, value: Metadata) -> Result<()> {
        assert_eq!(value, encode(body)?);
        Ok(())
    }
}

include!("methods.rs");
mod native;

/// Binary fractions make every corner and translated dimension exactly representable.
fn source(i: usize) -> Brep {
    let at = [(i % 7) as f64 - 3., (i % 13) as f64 - 6., (i % 11) as f64 - 5.];
    let size = [(i % 17 + 1) as f64 / 8., (i % 19 + 3) as f64 / 4., (i % 23 + 5) as f64 / 2.];
    solidcore_ops::make_box(at, size).unwrap().to_record().unwrap().0
}

fn vertices(record: &Brep) -> Vec<[f64; 3]> {
    let mut points: Vec<_> = record.vertices.iter().map(|v| v.point).collect();
    points.sort_by(|a, b| a.partial_cmp(b).unwrap());
    points
}

fn main() {
    let args: Vec<_> = std::env::args().collect();
    let dir = Path::new(&args[2]);
    std::fs::create_dir_all(dir).unwrap();
    for i in 0..128 {
        let path = dir.join(i.to_string());
        let expected = source(i);
        let bytes = if args[1] == "write" {
            let mut body = Body::from_record_unheld(expected.clone()).unwrap();
            body.size = 8.;
            body.color = Some([1., 0., 0.]);
            body.regularization_protected = true;
            let saved = Loopback { body }.store().unwrap().unwrap();
            assert_eq!(saved.version, VERSION);
            std::fs::write(&path, &saved.bytes).unwrap();
            saved.bytes
        } else {
            std::fs::read(&path).unwrap()
        };
        let mut stored = StoredBody { version: VERSION.into(), bytes };
        let restored = restore(&stored).unwrap();
        assert_eq!(vertices(&restored.record), vertices(&expected));
        assert_eq!((restored.face_count(), restored.edge_count()), (6, 12));
        let again = Loopback { body: restored }.store().unwrap().unwrap();
        assert_eq!(again.bytes, stored.bytes);
        stored.version.push('X');
        assert!(restore(&stored).is_err());
        stored.version.pop();
        stored.bytes.push(0);
        assert!(restore(&stored).is_err());
        stored.bytes.truncate(stored.bytes.len() / 2);
        assert!(restore(&stored).is_err());
    }
    if args[1] == "write" {
        let mut record = source(0);
        record.vertices[0].point[0] += 0.5;
        let body = Body::from_record_unheld(record).unwrap();
        let saved = Loopback { body }.store().unwrap().unwrap();
        assert!(restore(&saved).is_ok());
        std::fs::write(dir.join("off-edge"), saved.bytes).unwrap();
    }
    println!("{VERSION} 128");
}
