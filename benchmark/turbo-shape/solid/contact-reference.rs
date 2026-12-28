//! Native reference runner for SolidCore 2e34587e contact queries.
//! Each line selects a predicate and supplies two original closed primitives.
use solidcore_ops::{
    Body, BooleanOp, Error, boolean::boolean, make_box, make_cylinder, make_sphere,
};
use std::io::{self, BufRead};
use std::str::SplitWhitespace;

fn point(row: &mut SplitWhitespace<'_>) -> [f64; 3] {
    std::array::from_fn(|_| row.next().unwrap().parse().unwrap())
}

fn body(row: &mut SplitWhitespace<'_>) -> Body {
    let kind = row.next().unwrap();
    let origin = point(row);
    let size = point(row);
    match kind {
        "B" => make_box(origin, size).unwrap(),
        "S" => make_sphere(origin, size[0]).unwrap(),
        "C" => make_cylinder(origin, size[0], size[1]).unwrap(),
        "T" => {
            let mut start = origin;
            start[2] -= size[1];
            let blank = make_cylinder(origin, size[0], size[1]).unwrap();
            let hole = make_cylinder(start, size[2], 3. * size[1]).unwrap();
            boolean(blank, hole, BooleanOp::Subtract).unwrap().unwrap()
        }
        _ => panic!("unknown primitive"),
    }
}

fn main() {
    solidcore_ops::session::set_thread_fixes(
        solidcore::kernel::UpstreamFixes::NAMES.iter().copied(),
    )
    .unwrap();
    let repeats = std::env::var("TS_CONTACT_REPEAT")
        .map(|s| s.parse::<usize>().unwrap())
        .unwrap_or(0);
    for line in io::stdin().lock().lines() {
        let line = line.unwrap();
        let mut row = line.split_whitespace();
        let op = row.next().unwrap();
        let tol = f64::from_bits(row.next().unwrap().parse().unwrap());
        let mut budget: usize = row.next().unwrap().parse().unwrap();
        let a = body(&mut row);
        let b = body(&mut row);
        assert!(row.next().is_none());
        let sizes = [a.counts().unwrap(), b.counts().unwrap()];
        let mut bounds = [0_f64; 2];
        let result = match op {
            "M" => a.meets(&b, tol).map(Some),
            "I" => {
                let warm = a.interiors_disjoint(&b);
                if repeats > 0 {
                    let expected = *warm.as_ref().unwrap();
                    let begin = std::time::Instant::now();
                    for _ in 0..repeats {
                        assert_eq!(
                            std::hint::black_box(&a).interiors_disjoint(&b).unwrap(),
                            expected
                        );
                    }
                    eprintln!("{}", begin.elapsed().as_nanos());
                }
                warm
            }
            "P" => a.penetration(&b, tol, &mut budget).map(|depth| {
                depth.map(|(lo, hi)| {
                    assert!(lo.is_finite() && hi.is_finite() && lo >= 0. && lo <= hi);
                    bounds = [lo, hi];
                    true
                })
            }),
            _ => panic!("unknown operation"),
        };
        let status = match result {
            Ok(Some(true)) if op == "P" => "bracket",
            Ok(Some(true)) => "yes",
            Ok(Some(false)) => "no",
            Ok(None) | Err(Error::ContactUndecided { .. }) => "undecided",
            Err(Error::Refused { .. }) => "invalid",
            Err(Error::OutOfFuel { .. }) => "work-limit",
            Err(error) => panic!("{line} {error:?}"),
        };
        assert_eq!(sizes, [a.counts().unwrap(), b.counts().unwrap()]);
        println!(
            "{status} {budget} {} {} {} {} {} {} {} {}",
            bounds[0].to_bits(),
            bounds[1].to_bits(),
            sizes[0][0],
            sizes[0][1],
            sizes[0][2],
            sizes[1][0],
            sizes[1][1],
            sizes[1][2]
        );
    }
}
