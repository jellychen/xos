//! Spatial loop direction and homogeneous span probes using the pinned Rust kernels.
use cad_geom::bezier::{HPoint, SpaceBezier};
use solidcore_ops::curve_sweep as sweep;
use std::io::{self, Write};

fn main() {
    solidcore_ops::session::set_thread_fixes(
        solidcore_kernel::kernel::UpstreamFixes::NAMES.iter().copied(),
    ).unwrap();
    let mut out = io::BufWriter::new(io::stdout().lock());
    for i in 0..100_000usize {
        let scale = 2_f64.powi((i % 33) as i32 - 16);
        let base = ((i * 311) % 100_003) as f64 / 128.;
        let point = |x: f64, y: f64, z: f64| [base + scale*x, scale*y - base, z*scale];
        let a = point(0., 0., 0.);
        let b = point(5., 0., 1.);
        let c = point(5., 4., 2.);
        let d = point(0., 4., -1.);
        let p = match i % 8 {
            0 => vec![a,b,c,d,a],
            1 => vec![a,d,c,b,a],
            2 => vec![a,c,d,point(4.,0.,2.),a],
            3 => vec![a,b,c,point(2.,0.,7.),d,a],
            4 => vec![a,b,b,c,d,a],
            5 => vec![a,b,point(4.,1e-10,5.),a],
            6 => vec![a,b,c,point(2.,1.,-3.),d,a],
            _ => vec![a,b,c,d,b,a],
        };
        let axis = match (i/8) % 4 {
            0 => [0.,0.,1.],
            1 => [0.,0.,-1.],
            2 => [3.,-4.,7.],
            _ => [0.,1.,0.],
        };
        let tag = sweep::loop_turn(&p, axis).map_or(0, |x| if x {1} else {-1});
        writeln!(out, "{tag}").unwrap();
    }

    for i in 0..2048usize {
        let row: Vec<_> = (0..=1+i%9).map(|j| {
            let w = 0.5 + ((i+3*j)%13) as f64/8.;
            HPoint { x: j as f64*w, y: ((j*j+7*i)%19) as f64*w,
                     z: ((j*17+i)%31) as f64*w, w }
        }).collect();
        let span = SpaceBezier::new(&row).unwrap();
        let length = span.length().unwrap();
        let points = span.polyline((length*1e-3).max(1e-9));
        write!(out, "{} {}", length.to_bits(), points.len()).unwrap();
        for p in points {
            write!(out, " {} {} {}", p.x.to_bits(), p.y.to_bits(), p.z.to_bits()).unwrap();
        }
        writeln!(out).unwrap();
    }
    for i in 0..512usize {
        use solidcore_ops::sweep::{planar_faces, Curve};
        let x = 8. + (i % 23) as f64;
        let y = 9. + (i % 19) as f64;
        let h = 1. + (i % 113) as f64 / 8.;
        let source = solidcore_ops::make_box([0.; 3], [x, y, 20.]).unwrap();
        let rim = [[-2.,-2.,h], [x+2.,-2.,h], [x+2.,y+2.,h], [-2.,y+2.,h]];
        let edges = (0..4).map(|k| Curve::Line {
            start: rim[k], end: rim[(k+1)%4],
        }).collect::<Vec<_>>();
        let sheet = planar_faces(&edges).unwrap();
        let (_, order) = sheet.to_record().unwrap();
        let (back, front) = solidcore_ops::split::split_body_by_sheet(&source, &sheet, &order, 0)
            .unwrap().unwrap();
        for part in [back, front] {
            assert!(part.is_manifold_solid().unwrap());
            let m = part.mass_properties(1e-9).unwrap();
            let [faces, edges, vertices] = part.counts().unwrap();
            let integers = [m.volume,m.area,m.centroid[0],m.centroid[1],m.centroid[2]]
                .map(|x| {
                    let value = x*16.;
                    assert!((value-value.round()).abs()<1e-7);
                    value.round() as i64
                });
            let [v,a,cx,cy,cz] = integers;
            writeln!(out,"{faces} {edges} {vertices} {v} {a} {cx} {cy} {cz}").unwrap();
        }
    }
}
