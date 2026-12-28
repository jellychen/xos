//! Native SolidCraft adapter replay for record-backed solids without operation history.

#![allow(dead_code)]
extern crate self as solidcraft_kernel_api;

use solidcore_record::brep::{self, Brep, history::History};

include!("api.rs");
include!("adapter.rs");

mod exact;

const BREP_COORDINATE_CEILING: &str = "non-finite or excessive coordinate";
type Result<T, E = KernelError> = std::result::Result<T, E>;

#[derive(Debug)]
pub enum KernelError {
    Invalid(String),
    Failed(String),
    CoordinateCeiling,
}

/// The isolated driver keeps only ready records. All imports go through solid_record.
#[derive(Debug)]
pub struct Body {
    record: Brep,
    mesh: bool,
}

impl Body {
    fn from_record(record: Brep) -> Result<Self> {
        Ok(Self { record: solid_record(record)?, mesh: false })
    }

    fn record(&self) -> &Brep {
        &self.record
    }

    fn history(&self) -> Option<&History> {
        None
    }

    fn is_mesh(&self) -> bool {
        self.mesh
    }
}

/// Compare canonical counts and all vertex coordinates independent of vertex numbering.
fn signature(record: &Brep) -> String {
    let mut points: Vec<_> = record.vertices.iter().map(|v| v.point).collect();
    points.sort_by(|a, b| a.partial_cmp(b).unwrap());
    let mut row = format!("{} {} {}", points.len(), record.edges.len(), record.faces.len());
    for point in points {
        for v in point {
            row.push_str(&format!(" {}", (v * 8.0).round() as i64));
        }
    }
    row
}

fn main() {
    let backend = Solidcore;
    println!("{}", backend.version());
    println!("{}", backend.takes_exact() as u8);
    for &op in OpKind::ALL {
        println!("{} {}", op.name(), if backend.supports(op) == Support::Yes { "yes" } else { "no" });
    }
    for i in 0..256 {
        let at = [(i % 7) as f64 - 3.0, (i % 13) as f64 - 6.0, (i % 11) as f64 - 5.0];
        let size = [(i % 17 + 1) as f64 / 8., (i % 19 + 3) as f64 / 4., (i % 23 + 5) as f64 / 2.];
        let (record, _) = solidcore_ops::make_box(at, size).unwrap().to_record().unwrap();
        let body = backend.import(&record).unwrap();
        let saved = backend.export(&body).unwrap();
        assert!(saved.history.is_none() && saved.record == record);
        let exact = backend.export_exact(&body).unwrap().unwrap();
        assert!(exact.history.is_none());
        let clone = backend.import_exact(&exact.body).unwrap().unwrap();
        let other = backend.export(&clone).unwrap();
        assert_eq!(signature(&saved.record), signature(&other.record));
        let mut bad = record;
        bad.vertices[0].point[0] = f64::NAN;
        let mut rejected = exact.body;
        rejected.shells[0][0] = u32::MAX;
        println!("{} {} {}", signature(&other.record), backend.import(&bad).is_err() as u8,
                 backend.import_exact(&rejected).unwrap().is_err() as u8);
    }
    let mesh = Body { record: empty_record(), mesh: true };
    println!("{} {} {}", backend.import(&mesh.record).is_err() as u8,
             backend.export(&mesh).is_err() as u8,
             backend.export_exact(&mesh).unwrap().is_err() as u8);
}
