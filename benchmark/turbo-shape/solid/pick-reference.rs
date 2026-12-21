//! Reference picks on a box, indexed by incident corner masks rather than record order.
use solidcore_ops::pick::{edge_end, stored_edge, stored_face, EdgeEnd};
use std::io::{self, Read, Write};

fn main() {
    let fixes = solidcore_kernel::kernel::UpstreamFixes::NAMES.iter().copied();
    solidcore_ops::session::set_thread_fixes(fixes).unwrap();
    let mut text = String::new();
    io::stdin().read_to_string(&mut text).unwrap();
    let mut out = io::BufWriter::new(io::stdout().lock());
    let mut fields = text.split_whitespace().map(|s| s.parse::<f64>().unwrap());
    while let Some(d) = fields.next() {
        let _degrees = fields.next().unwrap();
        let count = fields.next().unwrap() as usize;
        let body = solidcore_ops::make_box([0.; 3], [d, 2. * d, 3. * d]).unwrap();
        let (record, _) = body.to_record().unwrap();
        let mut faces = vec![0u32; record.faces.len()];
        let mut edges = vec![];
        for (id, edge) in record.edges.iter().enumerate() {
            let mut mask = 0u32;
            for index in edge.vertices {
                let [x, y, z] = record.vertices[index as usize].point;
                mask |= 1u32 << ((x > 0.) as u32 + 2 * (y > 0.) as u32 + 4 * (z > 0.) as u32);
            }
            edges.push((mask, id));
            for side in &edge.uses {
                faces[side.face as usize] |= mask;
            }
        }
        if count == 0 {
            for (mask, _) in &edges {
                write!(out, "{mask} ").unwrap();
            }
            writeln!(out).unwrap();
            continue;
        }
        let mut sorted = faces
            .iter()
            .enumerate()
            .map(|(i, &m)| (m, i))
            .collect::<Vec<_>>();
        sorted.sort();
        edges.sort();
        write!(out, "-1").unwrap();
        for (mask, _) in sorted.iter().chain(&edges) {
            write!(out, " {mask}").unwrap();
        }
        writeln!(out).unwrap();
        for _ in 0..count {
            let mut xyz = || std::array::from_fn(|_| fields.next().unwrap());
            let p = xyz();
            let direction = xyz();
            let radius = fields.next().unwrap();
            let fm = sorted.iter().fold(0u32, |m, &(_, i)| {
                2 * m + stored_face(&record, i, p).unwrap() as u32
            });
            let em = edges.iter().fold(0u32, |m, &(_, i)| {
                2 * m + stored_edge(&record, i, p).unwrap() as u32
            });
            let result = match edge_end(&record, p, direction, radius).unwrap() {
                EdgeEnd::NotEdge => 0,
                EdgeEnd::Both => 256,
                EdgeEnd::Face(i) => faces[i],
            };
            writeln!(out, "{fm} {em} {result}").unwrap();
        }
    }
}
