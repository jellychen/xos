//! Reads full placed spheres from the public SolidCore primitive and record paths.
use solidcore_record::brep::{Curve, Loop, Surface};
use std::io::{self, BufRead, Write};
use std::time::Instant;

fn main() {
    let timing = std::env::args().nth(1).as_deref() == Some("--time");
    solidcore_ops::session::set_thread_fixes(
        solidcore_kernel::kernel::UpstreamFixes::NAMES
            .iter()
            .copied(),
    )
    .unwrap();
    let mut out = io::BufWriter::new(io::stdout().lock());
    for row in io::stdin().lock().lines() {
        let line = row.unwrap();
        let mut fields = line.split_whitespace().map(|s| s.parse::<f64>().unwrap());
        let p = std::array::from_fn(|_| fields.next().unwrap());
        let radius = fields.next().unwrap();
        let mut matrix = [[0.; 4]; 4];
        for row in &mut matrix {
            for v in &mut row[..3] {
                *v = fields.next().unwrap();
            }
        }
        matrix[3][3] = 1.;
        let start = Instant::now();
        let body = solidcore_ops::make_sphere(p, radius).and_then(|b| {
            b.transform(&matrix)?;
            Ok(b)
        });
        if timing {
            writeln!(out, "{} {}", start.elapsed().as_nanos(), body.is_ok() as u8).unwrap();
            continue;
        }
        let Ok(body) = body else {
            writeln!(out, "0").unwrap();
            continue;
        };
        let (record, _) = body.to_record().unwrap();
        let face = &record.faces[0];
        let edge = &record.edges[0];
        let Loop::Edges { edges } = &face.loops[0] else {
            panic!()
        };
        let surface = face.nurbs.as_ref().unwrap_or(&face.surface);
        let curve = edge.nurbs.as_ref().unwrap_or(&edge.curve);
        let Surface::RationalSpline {
            u_knots,
            v_knots,
            homogeneous: net,
        } = surface
        else {
            panic!()
        };
        let Curve::RationalSpline {
            knots,
            homogeneous: meridian,
        } = curve
        else {
            panic!()
        };
        assert_eq!(edges.len(), 2);
        assert_eq!(edge.uses.len(), 2);
        assert_eq!(face.domain, [[0., 1.], [0., 1.]]);
        write!(
            out,
            "1 {} {} {} {} {} {} ",
            record.faces.len(),
            record.edges.len(),
            record.vertices.len(),
            edges[0].forward as u8,
            edges[1].forward as u8,
            matches!(face.surface, Surface::Sphere { .. }) as u8
        )
        .unwrap();
        for i in edge.vertices {
            for v in record.vertices[i as usize].point {
                write!(out, "{v} ").unwrap();
            }
        }
        for t in u_knots
            .iter()
            .chain(v_knots)
            .chain(net.iter().flatten().flatten())
            .chain(knots)
            .chain(meridian.iter().flatten())
        {
            write!(out, "{t} ").unwrap();
        }
        writeln!(out, "{}", edge.tolerance).unwrap();
    }
}
