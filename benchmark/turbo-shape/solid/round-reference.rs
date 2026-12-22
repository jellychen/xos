//! Evaluate midpoint distances and exact cylindrical support with the pinned Rust kernel.
use solidcore_ops::{make_box, make_cylinder, query::Query};
use std::io::{self, BufRead, Write};

fn main() {
    solidcore_ops::session::set_thread_fixes(solidcore_kernel::kernel::UpstreamFixes::NAMES.iter().copied()).unwrap();
    let mut out = io::BufWriter::new(io::stdout().lock());
    for row in io::stdin().lock().lines() {
        let row = row.unwrap();
        let mut read = row.split_whitespace().map(|s| s.parse::<f64>().unwrap());
        let kind = read.next().unwrap() as usize;
        let origin = std::array::from_fn(|_| read.next().unwrap());
        let size = std::array::from_fn(|_| read.next().unwrap());
        if kind == 0 {
            let other_origin = std::array::from_fn(|i| origin[i] + read.next().unwrap());
            let body = make_box(origin, size).unwrap();
            let target = make_box(other_origin, size).unwrap();
            let (record, order) = body.to_record().unwrap();
            let (_, target_order) = target.to_record().unwrap();
            let mut hits = Vec::new();
            for (id, edge) in record.edges.iter().enumerate() {
                let mut mask = 0_u32;
                for v in edge.vertices {
                    let [x,y,z] = record.vertices[v as usize].point;
                    mask |= 1 << ((x > origin[0]) as u32 + 2*(y > origin[1]) as u32 + 4*(z > origin[2]) as u32);
                }
                let d = body.edge_middle_nearest_distance(&order, id, &target, &target_order).unwrap().unwrap();
                hits.push((mask, d));
            }
            hits.sort_by_key(|h| h.0);
            for (mask, d) in hits {
                write!(out, "{mask} {d} ").unwrap();
            }
        } else {
            assert_eq!(kind, 1);
            let body = make_cylinder(origin, size[0], size[2]).unwrap();
            let (record, _) = body.to_record().unwrap();
            let query = Query::new(&record);
            let (o, a, radius, range, internal) = (0..record.faces.len())
                .find_map(|i| query.cylinder_face(i, 1e-9)).unwrap();
            let lo = o.z + range[0] * a.z;
            let hi = o.z + range[1] * a.z;
            for _ in 0..2 {
                write!(out, "{} {radius} {} {} {} ", a.z.abs(), lo.min(hi), lo.max(hi), internal as u8).unwrap();
            }
        }
        writeln!(out).unwrap();
    }
}
