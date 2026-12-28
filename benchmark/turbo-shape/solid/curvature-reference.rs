//! Native SolidCore comparison for two-contact and curvature-continuous blends.
#[path = "native-edges.rs"]
mod common;
use solidcore_ops::{Blend, CheckLevel, Corners, blend, blend::fillet_two_distances, make_box};
use solidcore_record::brep::Surface;
use std::io::{self, BufRead};

fn main() {
    common::all_fixes();
    for line in io::stdin().lock().lines() {
        let line = line.unwrap();
        let mut words = line.split_ascii_whitespace();
        let kind = words.next().unwrap();
        let mut num = || words.next().unwrap().parse::<f64>().unwrap();
        let body = make_box([0.; 3], [num(), num(), num()]).unwrap();
        let (a, b, flip) = (num(), num(), num() != 0.);
        let mut edges = Vec::new();
        while let Some(x) = words.next() {
            let p = [
                x.parse().unwrap(),
                words.next().unwrap().parse().unwrap(),
                words.next().unwrap().parse().unwrap(),
            ];
            edges.push(common::edge_at(&body, p));
        }
        let result = match kind {
            "G" => blend(&body, Blend::Curvature, &edges, &[a], &[], Corners::Filled).map(|_| ()),
            "T" => fillet_two_distances(&body, &edges, [a, b], flip),
            _ => panic!("unknown section"),
        };
        if let Err(error) = result {
            println!("rejected {error:?}");
            continue;
        }
        let (record, _) = body.to_record().unwrap();
        let status = if body.check(CheckLevel::All).unwrap().is_valid() {
            "ok"
        } else {
            "invalid"
        };
        print!(
            "{status} {} {} {} {}",
            record.vertices.len(),
            record.edges.len(),
            record.faces.len(),
            body.volume(1e-11).unwrap()
        );
        for v in &record.vertices {
            for x in v.point {
                print!(" {x}");
            }
        }
        for face in &record.faces {
            if let Surface::RationalSpline {
                homogeneous,
                u_knots,
                v_knots,
            } = face.parameters()
            {
                let u = homogeneous.len();
                let v = homogeneous[0].len();
                let du = u_knots.len() - u - 1;
                let dv = v_knots.len() - v - 1;
                if du == 1 && dv == 1 {
                    continue;
                }
                print!(" {du} {dv} {u} {v}");
                for row in homogeneous {
                    for point in row {
                        for x in point {
                            print!(" {x}");
                        }
                    }
                }
            }
        }
        println!();
    }
}
