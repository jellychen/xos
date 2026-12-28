//! Evaluate the original outline query and report its native edge intervals.
use solidcore_ops::{make_box, make_cone, make_cylinder, query::Query};
use solidcore_record::Vec3;
use std::io::{self, BufRead, Write};

fn main() {
    let mut out = io::BufWriter::new(io::stdout().lock());
    for line in io::stdin().lock().lines() {
        let row = line.unwrap();
        let values: Vec<f64> = row.split_whitespace().map(|s| s.parse().unwrap()).collect();
        let [kind, x, y, z, a, b, h, u, v, w]: [f64; 10] = values.try_into().unwrap();
        let p = [x, y, z];
        let body = match kind as u8 {
            0 => make_box(p, [a, b, h]),
            1 => make_cylinder(p, a, h),
            _ => make_cone(p, a, b, h),
        }
        .unwrap();
        let (record, _) = body.to_record().unwrap();
        let q = Query::new(&record);
        let Ok(parts) = q.outline_stretches(Vec3::new(u, v, w), a + b + h) else {
            writeln!(out, "-1").unwrap();
            continue;
        };
        write!(out, "{}", parts.len()).unwrap();
        for s in parts {
            write!(
                out,
                " {} {} {} {}",
                s.edge, s.whole as u8, s.range[0], s.range[1]
            )
            .unwrap();
            for p in s.ends {
                write!(out, " {} {} {}", p.x, p.y, p.z).unwrap();
            }
        }
        writeln!(out).unwrap();
    }
}
