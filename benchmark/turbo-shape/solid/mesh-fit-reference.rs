//! Runs the pinned SolidCore mesh-fit record entry points outside the C++ library.
use solidcore::kernel::UpstreamFixes;
use solidcore_ops::{Body, CheckLevel, mesh_fit, session};
use solidcore_record::Vec3;
use std::io::{self, BufRead};

fn main() {
    session::set_thread_fixes(UpstreamFixes::NAMES.iter().copied()).unwrap();
    for row in io::stdin().lock().lines() {
        let line = row.unwrap();
        let mut tokens = line.split_whitespace();
        let id = tokens.next().unwrap();
        let op = tokens.next().unwrap();
        let mut number = || tokens.next().unwrap().parse::<f64>().unwrap();
        let tolerance = number();
        let np = number() as usize;
        let nt = number() as usize;
        let p: Vec<_> = (0..np)
            .map(|_| Vec3::new(number(), number(), number()))
            .collect();
        let t: Vec<_> = (0..nt)
            .map(|_| [number() as u32, number() as u32, number() as u32])
            .collect();
        assert!(tokens.next().is_none());
        print!("{id}");
        if op == "R" {
            if let Ok(m) = mesh_fit::repair_mesh(&p, &t, &|| false) {
                let r = m.report;
                print!(" repair");
                for count in [
                    r.triangles_before,
                    r.triangles_after,
                    r.facets_doubled,
                    r.edges_split,
                    r.facets_unhooked,
                    r.holes_filled,
                    r.triangles_added,
                    r.pieces_removed,
                    r.triangles_removed,
                    r.slivers_removed,
                    r.folds_laid_flat,
                    r.corners_merged,
                    r.open_edges,
                    r.crowded_edges,
                    r.sheets_left_open,
                    usize::from(r.shells_sharing_edges),
                    m.positions.len(),
                ] {
                    print!(" {count}");
                }
                for x in m.positions {
                    print!(" {} {} {}", x.x, x.y, x.z);
                }
                for [a, b, c] in m.triangles {
                    print!(" {a} {b} {c}");
                }
                println!();
            } else {
                println!(" refused");
            }
        } else if let Ok(m) = mesh_fit::reconstruct_mesh(&p, &t, tolerance) {
            let record = m.body;
            if let Ok((body, _)) = Body::from_record(&record, false) {
                let ok = body.check(CheckLevel::All).is_ok_and(|x| x.is_valid());
                let [nf, ne, nv] = body.counts().unwrap();
                let area = body.area(1e-9).unwrap_or(f64::NAN);
                let volume = body.volume(1e-9).unwrap_or(f64::NAN);
                print!(" {:?} {ok} {nv} {ne} {nf} {area} {volume}", m.kind);
                for v in record.vertices {
                    let [x, y, z] = v.point;
                    print!(" {x} {y} {z}");
                }
                println!();
            } else {
                println!(" invalid-record");
            }
        } else {
            println!(" refused");
        }
    }
}
