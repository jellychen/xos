//! External oracle for the pinned SolidCraft checkout. No Rust code enters the C++ target.
use solidcore_nurbs::plan::EvalSurface;
use solidcore_nurbs::knot_cut::segment_guide_data;
use solidcore_tess::{plan, MeshTolerance};
use rayon::prelude::*;
use std::env;
use std::fs::{read_to_string, File};
use std::hint::black_box;
use std::io::{BufWriter, Write};
use std::time::Instant;

fn main() {
    let args: Vec<_> = env::args().collect();
    let rounds: usize = args[3].parse().unwrap();
    let input = read_to_string(&args[1]).unwrap();
    let mut output = BufWriter::new(File::create(&args[2]).unwrap());
    if args.len() == 6 {
        let record = serde_json::from_str(&input).unwrap();
        let tolerance = MeshTolerance::chord(args[4].parse().unwrap());
        let size: f64 = args[5].parse().unwrap();
        for round in 0..rounds {
            let start = Instant::now();
            let (layout, stats) = plan(black_box(&record), &tolerance, size).unwrap();
            let (mesh, refused) = black_box(layout.evaluate());
            let millis = start.elapsed().as_secs_f64() * 1000.;
            assert!(refused.is_empty() && stats.unmeshed.is_empty() && stats.lenient.is_empty());
            println!("mesh {} {} {millis} {} {}", mesh.positions.len(), mesh.triangles.len(),
                     stats.over_tolerance.len(), stats.edges_capped.len());
            if round == 0 {
                for t in &mesh.triangles {
                    for &i in t {
                        let p = mesh.positions[i as usize];
                        for a in [p.x, p.y, p.z] { output.write_all(&a.to_ne_bytes()).unwrap(); }
                    }
                }
            }
        }
        return;
    }

    let mut tokens = input.split_whitespace();
    while let Some(head) = tokens.next() {
        let nu: usize = head.parse().unwrap();
        let mut count = || tokens.next().unwrap().parse::<usize>().unwrap();
        let (nv, pu, pv, nx, ny) = (count(), count(), count(), count(), count());
        let mut scalar = || tokens.next().unwrap().parse::<f64>().unwrap();
        let u: Vec<_> = (0..nu+pu+1).map(|_| scalar()).collect();
        let v: Vec<_> = (0..nv+pv+1).map(|_| scalar()).collect();
        let ctrl: Vec<_> = (0..nu*nv).map(|_| [scalar(),scalar(),scalar(),scalar()]).collect();
        let xs: Vec<_> = (0..nx).map(|_| scalar()).collect();
        let ys: Vec<_> = (0..ny).map(|_| scalar()).collect();
        if args.get(4).is_some_and(|s| s == "cut") {
            let mut u_knots = Vec::new();
            let mut rows = Vec::new();
            for row in ctrl.chunks_exact(nu) {
                let (k, c) = segment_guide_data(pu, &u, row, 0.125, 0.875).unwrap();
                u_knots = k;
                rows.push(c);
            }
            let mut v_knots = Vec::new();
            let mut cols = Vec::new();
            for i in 0..rows[0].len() {
                let col: Vec<_> = rows.iter().map(|row| row[i]).collect();
                let (k, c) = segment_guide_data(pv, &v, &col, 0.1875, 0.8125).unwrap();
                v_knots = k;
                cols.push(c);
            }
            for k in [u_knots, v_knots] {
                output.write_all(&(k.len() as f64).to_ne_bytes()).unwrap();
                for t in k { output.write_all(&t.to_ne_bytes()).unwrap(); }
            }
            for j in 0..cols[0].len() {
                for col in &cols {
                    for a in col[j] { output.write_all(&a.to_ne_bytes()).unwrap(); }
                }
            }
            println!("cut {} {}", cols.len(), cols[0].len());
            continue;
        }
        let s = EvalSurface::nurbs([pu,pv], [u,v], [nu,nv], ctrl);
        let parallel = env::var("RAYON_NUM_THREADS").unwrap_or_else(|_| "1".into()) != "1";
        for round in 0..rounds {
            let start = Instant::now();
            let jets = if parallel {
                (0..nx*ny).into_par_iter().with_min_len(4096)
                    .map(|i| s.jet(xs[i%nx],ys[i/nx]).expect("invalid fixture"))
                    .collect::<Vec<_>>()
            } else {
                let mut samples = Vec::with_capacity(nx*ny);
                for &y in &ys {
                    for &x in &xs {
                        samples.push(s.jet(x,y).expect("invalid fixture"));
                    }
                }
                samples
            };
            let millis = black_box(start.elapsed()).as_secs_f64()*1000.;
            black_box(&jets);
            println!("jet {nx} {ny} {millis}");
            if round == 0 {
                for j in jets {
                    for p in [j.point,j.du,j.dv,j.duu,j.duv,j.dvv] {
                        for a in [p.x,p.y,p.z] {output.write_all(&a.to_ne_bytes()).unwrap();}
                    }
                }
            }
        }
    }
    output.flush().unwrap();
}
