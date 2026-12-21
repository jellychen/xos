//! Native SolidCore swept material with independent mass and closure checks.

use std::io::{self, BufRead};
use std::time::{Duration, Instant};
use solidcore_ops::swept_volume::{swept_volume, Motion};
use solidcore_ops::{make_box, make_cylinder};

pub fn trial() {
    solidcore_ops::session::set_thread_fixes(
        solidcore_kernel::kernel::UpstreamFixes::NAMES.iter().copied(),
    ).unwrap();
    let mut elapsed = Duration::ZERO;
    for line in io::stdin().lock().lines() {
        let line = line.unwrap();
        let mut values = line.split_whitespace().map(|s| s.parse::<f64>().unwrap());
        let mut take = || values.next().unwrap();
        let (id, kind) = (take() as usize, take() as usize);
        let (x, y, z) = (take(), take(), take());
        let by = [take(), take(), take()];
        let tool = match kind {
            0..=2 => make_box([0.; 3], [x, y, z]),
            6 => make_cylinder([y, 0., 0.], x, z),
            _ => make_cylinder([0.; 3], x, z),
        }.unwrap();
        let axis = [0., 0., 1.];
        let motion = match kind {
            6 => Motion::Turn { point: [0.; 3], axis, angle: by[0] },
            7 => Motion::Screw { point: [0.; 3], axis, angle: by[0], rise: by[2] },
            _ => Motion::Slide { by },
        };
        let start = Instant::now();
        let output = swept_volume(&tool, &motion);
        if id != 0 {
            elapsed += start.elapsed();
        }
        let body = match output {
            Ok(value) => value,
            Err(error) => {
                eprintln!("motion_error {id} {error:?}");
                println!("{id} refused");
                continue;
            }
        };
        if !matches!(body.is_manifold_solid(), Ok(true)) {
            println!("{id} nonmanifold");
            continue;
        }
        let Ok(m) = body.mass_properties(1e-9) else {
            println!("{id} mass");
            continue;
        };
        let [f, e, v] = body.counts().unwrap();
        println!("{id} {v} {e} {f} {} {} {} {} {}", m.area, m.volume,
                 m.centroid[0], m.centroid[1], m.centroid[2]);
    }
    eprintln!("motion_ns {}", elapsed.as_nanos());
}
