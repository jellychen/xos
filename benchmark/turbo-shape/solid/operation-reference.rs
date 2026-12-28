//! Compare owned boolean reductions and conical end cuts in SolidCore.
use solidcore_ops::{
    blend::chamfer_end_by_cone,
    boolean::{boolean, union_all},
    make_box, make_cylinder, BooleanOp, Contract,
};
use std::io::{self, BufRead};
use std::time::{Duration, Instant};

include!("blend-reference.rs");

fn main() {
    if matches!(
        std::env::args().nth(1).as_deref(),
        Some("--blend-trial" | "--chains")
    ) {
        return blend_trial();
    }
    solidcore_ops::session::set_thread_fixes(
        solidcore_kernel::kernel::UpstreamFixes::NAMES
            .iter()
            .copied(),
    )
    .unwrap();
    let mut elapsed = Duration::ZERO;
    for line in io::stdin().lock().lines() {
        let line = line.unwrap();
        let mut it = line.split_whitespace().map(|x| x.parse::<f64>().unwrap());
        let mut next = || it.next().unwrap();
        let (id, kind) = (next() as usize, next() as usize);
        let start;
        let result = if kind == 14 {
            let (r, h, d, t, s) = (next(), next(), next(), next(), next());
            let b = make_cylinder([0.; 3], r, h).unwrap();
            let z = if s > 0. { h } else { 0. };
            start = Instant::now();
            chamfer_end_by_cone(
                &b,
                [0., 0., z],
                [0., 0., s],
                r,
                d,
                t,
                false,
                h,
                Contract::Closed,
            )
            .map(|_| Some(b))
        } else {
            let n = next() as usize;
            let mut boxes = (0..n)
                .map(|_| make_box([next(), next(), next()], [next(), next(), next()]).unwrap())
                .collect::<Vec<_>>();
            start = Instant::now();
            if kind == 10 {
                union_all(boxes).map(Some)
            } else {
                let b = boxes.pop().unwrap();
                boolean(
                    boxes.pop().unwrap(),
                    b,
                    [BooleanOp::Union, BooleanOp::Subtract, BooleanOp::Intersect][kind - 11],
                )
            }
        };
        if id > 0 {
            elapsed += start.elapsed();
        }
        match result {
            Err(_) => println!("{id} refused"),
            Ok(None) => println!("{id} empty"),
            Ok(Some(b)) => {
                if !matches!(b.is_manifold_solid(), Ok(true)) {
                    println!("{id} nonmanifold");
                    continue;
                }
                let Ok(m) = b.mass_properties(1e-9) else {
                    println!("{id} mass");
                    continue;
                };
                let [f, e, v] = b.counts().unwrap();
                println!(
                    "{id} {v} {e} {f} {} {} {} {} {}",
                    m.area, m.volume, m.centroid[0], m.centroid[1], m.centroid[2]
                );
            }
        }
    }
    eprintln!("operation_ns {}", elapsed.as_nanos());
}
