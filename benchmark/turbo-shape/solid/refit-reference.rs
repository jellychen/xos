//! Reports every polynomial pole and the certified maximum movement from SolidCore.
use solidcore_kernel::nurbs::{
    math::{CPoint, NOW},
    srf_basic::Surface,
    srf_deviation::certified_distance,
    srf_rebuild::refit,
};
use solidcore_kernel::Kernel;
use std::io::{self, BufRead, Write};
use std::time::Instant;

fn main() {
    let time = std::env::args().nth(1).as_deref() == Some("--time");
    let mut out = io::BufWriter::new(io::stdout().lock());
    let kernel = Kernel::default();
    for row in io::stdin().lock().lines() {
        let line = row.unwrap();
        let mut values = line.split_whitespace().map(|s| s.parse::<f64>().unwrap());
        let mut read = || values.next().unwrap();
        let [nu, nv, p, q, du, dv, su, sv] = std::array::from_fn(|_| read() as usize);
        let u = (0..nu + p + 1).map(|_| read()).collect();
        let v = (0..nv + q + 1).map(|_| read()).collect();
        let net = (0..nu)
            .map(|_| {
                (0..nv)
                    .map(|_| CPoint::new(read(), read(), read(), NOW))
                    .collect()
            })
            .collect();
        let surface = Surface::new(net, p, q, u, v).unwrap();
        let start = Instant::now();
        let fit = refit(&kernel, &surface, [du, dv], [su, sv], 1 << 20).unwrap();
        if time {
            writeln!(out, "{}", start.elapsed().as_nanos()).unwrap();
            continue;
        }
        for x in fit.u_knots().iter().chain(fit.v_knots()) {
            write!(out, "{x} ").unwrap();
        }
        for h in fit.rows().flatten() {
            write!(out, "{} {} {} ", h.x, h.y, h.z).unwrap();
        }
        writeln!(out, "{}", certified_distance(&surface, &fit).unwrap()).unwrap();
    }
}
