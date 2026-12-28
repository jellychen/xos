//! Offline SolidCore comparison for bounded imprints and region selection.
use solidcore_ops::sweep::{planar_faces, Curve};
use solidcore_record::brep::Loop;
use std::io::{self, BufRead};
use std::time::Instant;

/// Read a group of oriented polygon rings without pre-processing endpoints.
fn curves(number: &mut impl FnMut() -> f64) -> Vec<Curve> {
    let mut result = Vec::new();
    for _ in 0..number() as usize {
        let ring = (0..number() as usize)
            .map(|_| [number(), number(), number()])
            .collect::<Vec<_>>();
        for i in 0..ring.len() {
            result.push(Curve::Line {
                start: ring[i],
                end: ring[(i + 1) % ring.len()],
            });
        }
    }
    result
}

/// Replay the original operations. Two ordered trims form the no-extension mutual test.
fn main() {
    use solidcore_ops::trim::{split_sheet, trim_sheet};
    let mode = std::env::args().nth(1).unwrap_or_default();
    solidcore_ops::session::set_thread_fixes(
        solidcore_kernel::kernel::UpstreamFixes::NAMES.iter().copied(),
    )
    .unwrap();
    for line in io::stdin().lock().lines() {
        let line = line.unwrap();
        let mut fields = line.split_whitespace();
        let mut read = || fields.next().unwrap().parse::<f64>().unwrap();
        let a = planar_faces(&curves(&mut read)).unwrap();
        let b = planar_faces(&curves(&mut read)).unwrap();
        let picks = if mode.is_empty() {
            Vec::new()
        } else {
            (0..read() as usize)
                .map(|_| [read(), read(), read()])
                .collect::<Vec<_>>()
        };
        assert!(fields.next().is_none());
        let start = Instant::now();
        let result = match mode.as_str() {
            "--trim" => trim_sheet(&a, &b, &picks).map(|body| vec![body]),
            "--mutual" => trim_sheet(&a, &b, &picks[..1]).and_then(|first| {
                trim_sheet(&b, &a, &picks[1..]).map(|second| vec![first, second])
            }),
            "" => split_sheet(&a, &b),
            _ => panic!("unknown operation"),
        };
        let ns = start.elapsed().as_nanos();
        let bodies = match result {
            Ok(parts) => parts,
            Err(solidcore_ops::Error::CurveDoesNotCut) if mode.is_empty() => Vec::new(),
            Err(error) => {
                eprintln!("{error:?}");
                println!("{ns} 0 0");
                continue;
            }
        };
        let records = bodies
            .iter()
            .map(|b| b.to_record().unwrap().0)
            .collect::<Vec<_>>();
        let count = records.iter().map(|r| r.faces.len()).sum::<usize>();
        print!("{ns} 1 {count}");
        for record in &records {
            for face in &record.faces {
                print!(" {}", face.loops.len());
                for ring in &face.loops {
                    let Loop::Edges { edges } = ring else {
                        panic!("unexpected pole")
                    };
                    print!(" {}", edges.len());
                    for usage in edges {
                        let edge = &record.edges[usage.edge as usize];
                        let id = edge.vertices[usize::from(!usage.forward)];
                        for x in record.vertices[id as usize].point {
                            print!(" {}", x.to_bits());
                        }
                    }
                }
            }
        }
        println!();
    }
}
